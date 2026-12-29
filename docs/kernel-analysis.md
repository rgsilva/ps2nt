# NTOSKRNL.EXE on the R5900: kernel analysis

Binary: `NTOSKRNL.EXE` of the Server CD, link date 1996-10-04, checksum 0x13afaa, with its .DBG file. The Workstation kernel that ps2nt runs has the same
code at the same symbol + offset (`docs/kernel-builds.md`).
Reference for the CPU: `probes/cp0probe/RESULTS.md`, section "Real console (2026-12-24)".
Actionable list: `docs/kernel-patches.md`. Listings are not in git (Microsoft code): `tools/ntdis/ntdis.py NAME` makes them from your own file.

## Conventions

- Addresses are link-time VAs. The image is linked at base 0x10000 and has a `.reloc` section, so the loader
  moves it. File offset = VA - 0x10000 for `.text`/INIT (the tools print it).
- **[seen 0xADDR]** = read in the disassembly at that address. **[memory]** = public NT/MIPS or R4000/R5900
  knowledge, not verified here. **[measure]** = needed a console run when this was written (results: `probes/cp0probe2/RESULTS.md`, `probes/cp0probe3/RESULTS.md`).
- PCR = 0xFFFFF000 (a wired TLB entry). `PCR+0x509` means byte 0xFFFFF509. NT code reaches it with `zero` as
  the base register (`lw x,-2807(zero)`).

## Tools (tools/ntdis/)

| tool | use |
|---|---|
| `ntdis.py NAME` | disassemble one function (objdump `mips:4000` in Docker, cached). Notes: call/branch targets with symbols, `lui`+low data refs, `gp:` refs, `PCR+0x..`, `R:TYPE` when the word has a base relocation. `--range A B`, `-n N`, `--xref SYM`, `--syms TEXT`, `-i IMAGE -d DBG` for HALs. |
| `cp0flow.py` | backward slice of the value of every `mtc0` to one CP0 register (default Status). |
| `shortloops.py` | short backward loops (R5900 short-loop erratum check). |
| `arcvec.py IMAGE` | ARC firmware vector calls (`SYSTEM_BLOCK->FirmwareVector[i]`). |

The objdump output is cached in `$NTDIS_CACHE` (default `$TMPDIR/ntdis-cache`).

---

## Q1. Vector install in KiSystemBegin

Listing: `ntdis.py KiSystemBegin`. `KiSystemBegin` (0x122630) falls through into `KiInitializeSystem` (0x122638).

Order of events [seen]:

1. 0x122648-0x122650: `Status = 0x20000000` (CU1 only; IE=0, EXL=0, BEV=0). Interrupts stay off until 0x122b58.
2. 0x1227f0 / 0x1227f8: first calls to `HalSweepIcache` / `HalSweepDcache` (HAL, through import thunks at
   0xa4888 / 0xa4878). The firmware vectors are still in place at this time.
3. Four copy loops. Each is `lw t5,0(t2); addiu t2,4; addiu t4,4; bne t2,t3,loop; sw t5,-4(t4)` (5 words):

| loop | source (default path, PRId 0x2e43) | dest | size |
|---|---|---|---|
| 0x122a10 | KiTbMissStartAddress3.x 0xb1914 .. 0xb194c | 0x80000000 | 0x38 (14 words) |
| 0x122a6c | KiXTbMissStartAddress3.x 0xbc91c .. 0xbc974 | 0x80000080 | 0x58 (22 words) |
| 0x122a98 | KiCacheErrorStartAddress 0xc2a68 .. 0xc2a88 | 0xA0000100 | 0x20 (8 words) |
| 0x122ac4 | KiGeneralException 0xeb358 .. 0xeb590 | 0x80000180 | 0x238 (142 words), ends at 0x800003b8 |

   Variant choice [seen 0x1229cc-0x122a08]: `(PRId & 0xfff0) == 0x420` takes 0xb1900 (2.x preamble + 3.x);
   `(PRId & 0xff00) == 0x900` (R10000) takes the 9.x code; any other PRId takes 3.x. Same logic for KiXTbMiss.
4. 0x122ad8-0x122ae8: `*(0xA0000400) = 0xBFC00300` (cache error routine pointer, see Q11).
5. 0x122aec / 0x122af4: second calls to `HalSweepIcache` / `HalSweepDcache`.
6. 0x122b18: `KiInitializeKernel`. Its first action is `HalInitializeProcessor` [seen 0x123a6c].

The general handler copy (0x80000180-0x800003b7) covers 0x80000200, the R5900 interrupt vector.

**Position independence** [seen, `ntdis.py KiGeneralException`]: all branches in KiGeneralException are
PC-relative and stay inside 0xeb358-0xeb590. Memory accesses use `zero` (PCR) or the stack. It leaves the copy
only by `j KiSystemServiceException` (0xeb4a8, absolute, relocated by the loader) and `jr t5` with
t5 = `PCR->XcodeDispatch[ExcCode]` (0xeb528). So the copy can run at any KSEG0 address in the same 256 MB region
as the kernel. The same is true for KiTbMiss 3.x (no branches) and KiXTbMiss (one `j KiInvalidUserAddress`).

**Window between the copy and the HAL** [seen 0x122ad4-0x122aec]: 4 ALU instructions and one KSEG1 store.
IE=0 since 0x122650. No TLB-mapped access, no LL/SC, no FP. So no exception and no interrupt can occur between
the end of the copy and the second `HalSweepIcache` call. The same holds up to `HalInitializeProcessor`
(0x122afc-0x122b18 and the prologue of KiInitializeKernel read the loader block and the boot stack, both KSEG0).

**Options**

| option | kernel patch | evaluation |
|---|---|---|
| A. HAL re-writes the vectors in its 2nd `HalSweepIcache` (or in `HalInitializeProcessor`) | none for the vectors | Recommended. The HAL puts its stub at 0x180 (emulator, then NT's handler), its interrupt stub at 0x200, its own refill handler at 0x000. NT's handler runs from a HAL copy (relocated, with the R5900 fixes of Q2 applied in the copy). The HAL must take the code from the kernel image (DllBase of ntoskrnl from the loader block + 0xdb358) and not from 0x80000180 if the short-loop erratum (Q11) can break NT's copy loop. |
| B. Change the copy destination | 1 word: 0x122ac0 `ori t4,t4,0x180` -> `ori t4,t4,0x800` | Works: NT's handler lands at 0x80000800-0x80000a38 and the firmware stubs at 0x180/0x200 stay. Then the LLAddr and Cause fixes must be file patches (Q2, Q4) and the 10 `sdc1` stay. Fallback. |
| C. Patch the copy call out | 4 words (`bne` or `sw` of the loop) | No gain over B: NT's handler must still exist somewhere. |
| D. Change the length | - | Not possible: the handler is one block; a shorter copy cuts the code. |

Smallest patch for (a)+(b)+(c): **option A, zero kernel words** for the vector install. Option B costs one word.

---

## Q2. KiGeneralException

Listing: `ntdis.py KiGeneralException`. Structure [seen]:

| offset | what |
|---|---|
| +0x0 | `mfc0 k0,Cause` |
| +0x4 | `mtc0 k1,LLAddr` - saves k1 in LLAddr (used as a scratch register) |
| +0x8..+0x10 | if `(Cause & 0x78) == 8` (ExcCode 2 or 3, TLBL/TLBS): TLB path |
| +0x18..+0x68 | TLB path: `tlbp` on BadVAddr. Miss (Index<0): this is a refill that came here because EXL=1 (fault on the page table during KiTbMiss). Load the PDE pair at `Context>>1`, `tlbwr`, `mtc0 zero,TagLo`, `eret`. |
| +0x6c..+0x8c | probe hit (TLB invalid): if BadVAddr is in 0xC0000000-0xC03FFFFF and TagLo != 0, the fault is on the page table during a refill: take the original address from LLAddr (`mfc0 k1,LLAddr` at +0x8c). |
| +0x90..+0xb8 | EPC -> PCR+0x5d4, BadVAddr -> PCR+0x5c8, t7/t8/t9 (64-bit) -> PCR+0x5d8/5e0/5e8. t9 = Status, t7 = Cause. `Status = 0x20000000` (+0xb8): EXL=0, KSU=kernel, IE=0, IM=0, CU1=1. |
| +0xbc..+0x104 | stack: from user (Status bit 4): `PCR->InitialStack(0x5cc) - 600`. From kernel: `sp - 600`, checked against `PCR->StackLimit(0x5d0)`; overflow switches to `PCR->PanicStack(0x5c4)` and forces ExcCode 30 (`t7 = 120`). |
| +0x108..+0x124 | trap frame (600 bytes): sp, gp, s8, ra, Fsr (`cfc1 $31` -> TF+0x1f0), Psr (Status -> TF+0x1f8). `gp = PCR+0x5f0`. |
| +0x12c..+0x154 | ExcCode 8 (syscall): `t0 = PCR->CurrentThread(0x514)`, `Status = t9 & ~0x1a` (keeps IE, EIE, IM), `j KiSystemServiceException`. |
| +0x158..+0x1e4 | all other codes: save all integer registers with `sd` (64-bit), HI/LO. `t5 = PCR+0x404[ExcCode]`. |
| +0x1e8..+0x220 | not an interrupt: 10 x `sdc1 $f0..$f18` into the trap frame, `t6 = PreviousMode`, `t9 &= ~0x1a`. Interrupt: skips the FP save. |
| +0x224..+0x234 | `t4 = 1`, `t8 = EPC (+4 if Cause.BD)`, `jr t5`. |

**Dispatch table** `PCR->XcodeDispatch[32]` at PCR+0x404, filled by KiSystemBegin [seen 0x122860-0x12296c]:
all 32 entries = KiInvalidException, then 0 KiInterruptException, 1 KiWriteMissException (TLB mod),
2 KiReadMissException, 3 KiWriteMissException, 4/5 Read/WriteAddressError, 6/7 Instruction/DataBusError,
8 KiSystemServiceException, 9 KiBreakpointException, **10 KiIllegalInstructionException**,
**11 KiCoprocessorUnusableException**, 12 IntegerOverflow, 13 KiTrapException, 14 KiInstructionCoherencyException,
**15 KiFloatingException**, 28 KiUserAddressErrorException, 30 KiPanicException, **31 KiDataCoherencyException**.
**23 (watch) = KiInvalidException.** The kernel fills this table, not the HAL. The HAL can change entries.

- ExcCode 10 (RI) and 11 (CpU): both raise STATUS_ILLEGAL_INSTRUCTION (0xc000001d) through KiExceptionDispatch
  [seen 0xaeb08, 0xaebe0]. NT has no lazy FP switch. A CpU for CP1 today: kernel and user Status always have
  CU1=1 (Q3), so it does not happen on an R4000. If it happens, the thread gets an illegal-instruction exception.
- ExcCode 15 (FPE): clears FCR31 bits 12-17 (`and 0xfffc0fff`), raises 0xc0000092 [seen 0xb120c-0xb122c].
  KiDispatchException then calls KiEmulateFloating for 0xc0000092 [seen 0xd4be0-0xd4bf8]. The R5900 FPU never
  raises FPE [memory], so this path is dead on the PS2.
- 23 and 31: never raised by the R5900 [memory]. 14/31 (VCEI/VCED) same.

**Interrupt dispatch** (`ntdis.py KiInterruptException`) [seen 0xb0978-0xb09f4]:

1. `t2 = (Cause >> 12) & 0xf` (IP7..IP4). If 0: `t2 = ((Cause >> 8) & 0xf) + 16` (IP3..IP0).
2. `newirql = PCR+0x4e0[t2]` (32-byte table: pending nibble -> IRQL).
3. `mask = PCR+0x500[newirql]` (IRQL -> Status IM byte).
4. If `PCR->CurrentIrql (0x509) >= newirql`: spurious, exit.
5. IRQL >= 3: switch to the interrupt stack (`KiSwitchStacks`, PCR+0x5c0) and call `PCR+0x4[newirql]`
   (`InterruptRoutine[]`). IRQL 1 or 2: `Status = (t9 & ~0xff1a) | mask<<8 | IE`, save volatile FP
   (KiSaveVolatileFloatState, 10 `sdc1`), call `InterruptRoutine[irql]`, restore FP (10 `ldc1`).

Both tables come from the **HAL**: `HalpInitializeInterrupts` (called by HalInitSystem) copies `HalpIrqlMask`
(32 bytes) to PCR+0x4e0 and `HalpIrqlTable` (9 bytes) to PCR+0x500 [seen HALFXS 0x800185e4-0x8001864c,
`ntdis.py HALFXS_HalpInitializeInterrupts`]. HALFXS values [seen]:
- PCR+0x4e0 (IP7:4 nibble): `04 05 06 06 07 07 07 07 08 ...`; PCR+0x4f0 (IP3:0): `00 01 02 02 03 03 03 03 04 ...`.
  So IPn maps to IRQL n+1: IP0->1 (APC), IP1->2 (DISPATCH), IP2->3, ..., IP7->8.
- PCR+0x500: `ff fe fc f8 f0 e0 c0 80 00`: IRQL n enables IM bits n..7.
- The kernel puts KiPassiveRelease/KiApcInterrupt/KiDispatchInterrupt in InterruptRoutine[0..2] and
  KxUnexpectedInterrupt elsewhere [seen 0x123c18-0x123c6c]. The HAL adds its routines (HALFXS: [7] clock, [8] profile).

So the R5900 lines need only HAL table values: IP2 (INTC) = byte bit 2, IP3 (DMAC) = bit 3, IP7 (timer) = bit 7.

**Status on exit** (`ntdis.py KiInterruptStackSwitch`, label KiServiceExit 0xa6894) [seen]:
`Status = 2` (EXL only), then `Status = TF.Psr` (through PCR+0x5d8), `EPC = TF.Fir`, `eret`.

**LLAddr** [seen +0x4, +0x8c, `ntdis.py KiTbMiss`]: KiTbMiss 3.x writes the PTE address into TagLo
(flag "refill in progress") and keeps the original BadVAddr in k1. If the PTE load faults, the general
handler saves k1 in LLAddr at +0x4 and reads it back at +0x8c to report the original fault address.
On the R5900, `mfc0` of reg 17 returns Config (measured), so the reported address would be 0x00073443.
This path runs on every first touch of a page whose page table page is not valid. **Must be fixed**
(patch group C, or in the HAL copy). If `mtc0` to reg 17 writes Config [measure M2], every TLB-class exception
would also write k1 into Config. This is a second reason to remove it.

**TagLo** is a flag only: NT tests `TagLo != 0` [seen 0xeb3dc]. The value written is a 0xC0xxxxxx address, so
bits 31:12 are enough. R5900 TagLo writability: [measure M3].

**KSEG0 stack switch**: none in the handler itself. The interrupt stack (PCR+0x5c0) and panic stack are KSEG0
blocks from the loader block. Thread stacks are TLB-mapped; the handler writes Status=0x20000000 (EXL=0)
before the first stack access, so a TLB miss on the stack goes to the normal refill vector.

---

## Q3. Status register model

All 341 Status writes were classified by backward slicing (`tools/ntdis/cp0flow.py`,
grouped: `status-writes-grouped.txt`). Kinds [seen]:

| kind | count | effect on EIE (bit 16) |
|---|---|---|
| `lui at,0x2000; mtc0` (disable; CU1 only) | 56 | clears EIE for a short time; every one is followed by a restore of a value read before it |
| `mfc0; and -2; mtc0` / `mfc0; ori 1; mtc0` (IE off/on) | about 170 | keeps EIE |
| `mfc0; and 0xffff00ff; or IrqlTable[irql]<<8; mtc0` (KeLowerIrql, KeRaiseIrql, inline IRQL changes) | about 20 | keeps EIE |
| `t9 & ~0x1a`, `t9 & ~0xff1a | mask | 1` (exception and interrupt paths, t9 = Status at entry) | about 20 | keeps EIE |
| restore of a saved register (s5/s6/s7/s8/v0/t0) | about 25 | keeps EIE if the saved value had it |
| `li k0,2; mtc0` then `mtc0 TF.Psr` (exception exit) | 1+1 | EIE comes from TF.Psr |
| `mtc0 zero` / restore (KiTbMiss 2.x, KiXTbMiss preamble) | 4 | not used for PRId 0x2e43 / not reachable |

Check [seen, script in this session]: no `mfc0 Status` follows a constant write on a straight-line path
(the only hit, 0xb0a5c KiContinueInterrupt, is a separate entry point that runs after a restore).

Sources of Status values that do not come from Status:
1. KiSystemBegin 0x122650: `0x20000000` (boot). The first enable is `mfc0 s8; ori 1; mtc0` at 0x122b3c-0x122b58,
   after KiInitializeKernel. s5/s6/s8 from here are the idle loop's Status values forever.
2. **User and context PSR constants** [seen]: KeContextToKframes 0xef3c8/0xef3dc and PspSetContext
   0xdd478/0xdd48c build TF.Psr:
   - user mode: `0xa00000b3 | PCR->IrqlTable[0] << 8` = CU3(bit31, XX on MIPS IV CPUs) | CU1 | KX | UX | KSU=user | EXL | IE.
   - kernel mode: `(Context.Psr & 0xd000ff33) | 0xa0000082`.
   These have **no EIE**. Every new user thread (KiInitializeContextThread -> KeContextToKframes, seen 0xde740),
   NtContinue and NtSetContextThread go through them. A user thread would run with IE=1, EIE=0: no clock
   interrupt while in user mode. **Must patch** (group A, 4 words).
3. Trap frame Psr: written only by KiGeneralException (= Status at entry), KiInvalidUserAddress,
   KeContextToKframes, PspSetContext [seen: all stores to TF+0x1f8 in the kernel].

Kernel threads: Status is per processor, not per thread. SwapContext saves Status in s7 and restores it
[seen 0xa25e0, 0xa2684]. KiThreadStartup only lowers IRQL [seen 0xb24b0].

**Decision for EIE**: in kernel mode EIE can stay set without kernel patches if the HAL sets it once with a
read-modify-write before 0x122b3c (in HalInitializeProcessor, HalInitSystem phase 0, or the vector hook).
For user mode, patch the 4 PSR words. Measure that exception entry and eret keep EIE [measure M8].

**IM bits**: the IM byte always comes from the HAL table PCR+0x500. IM0/IM1 do not exist on the R5900
(measured), so the software interrupt mask cannot work (Q4).

**KX/SX/UX/FR**: KX and UX are set in user PSRs; they do not exist on the R5900 (measured), the writes are
ignored. FR is never set. Effect: user TLB refills go to 0x000 (KiTbMiss) instead of 0x080 (KiXTbMiss).
That is correct for 32-bit addresses. Bit 31 (CU3) is set in user PSRs; R5900 behaviour unknown [measure M5].

**CU1**: kernel CU1 is always set (all constants have it; RMW keeps it). User PSR has CU1. CU1 can stay
set permanently. Nothing in the kernel depends on a CpU trap (CpU = illegal instruction). For the
"hardware FP registers as storage" plan this is what we want. For full IEEE in user mode, clear CU1 in
the user PSR: same 4 words with `lui at,0x0001` (EIE only). The kernel-mode path (`0xa0000082`) then still
gives CU1 to a user context set with PreviousMode=KernelMode (rare; FP then runs on hardware, not emulated).

---

## Q4. Software interrupts (Cause IP0/IP1)

NT uses both software interrupt bits [seen]:
- **Request**: `KiRequestSoftwareInterrupt(irql)` (0xc29cc, 221 callers): disable, `Cause |= 0x80 << irql`
  (IP0 = APC, IP1 = DISPATCH), restore Status. On an R4000 the interrupt is taken as soon as IRQL < level.
- Inline requests: KeUpdateRunTime 0xb6efc, KiDecrementQuantum 0xb6f9c, KeUpdateSystemTime 0xbea74,
  KiUnlockDispatcherDatabase 0xb2610 (IP1); SwapFromIdle 0xa2680 (IP0 if kernel APC pending); user APC before
  return to user mode (IP0): KiSwitchStacks 0xa681c, KiAlternateExit 0xa6964, KiInterruptExit 0xb0a3c,
  KiCallUserMode 0xc25b8, KiSystemServiceExit 0xedf10; IPI (MP only) 0xc0a74, 0xc0ab0.
- **Clear**: KiApcInterrupt 0xa5e58 (IP0), KiDispatchInterrupt 0xb26b8 (IP1), KiIdleLoop 0xbaff0 (IP1),
  KiContinueInterrupt 0xb0aac (IP0), KiSwapThreadExit 0x9de70 (IP0).
- **Polling** that already exists: interrupt exit at IRQL >= 3 tests Cause.IP1 and calls KiDispatchInterrupt
  if the old IRQL < 2 [seen 0xa67a8-0xa67f8]; KiContinueInterrupt then tests IP0 and calls KiDeliverApc if the
  old IRQL is 0 [seen 0xb0a70-0xb0ac4]; the idle loop polls the DPC queue [seen 0xbafdc].
- **Delivery**: KiInterruptException maps IP0 -> IRQL 1 -> KiApcInterrupt, IP1 -> IRQL 2 -> KiDispatchInterrupt.

Every site is a pair `mfc0 rX,Cause ... modify bits 8/9 ... mtc0 rX,Cause` (18 pairs, 2 of them MP-only IPI code). Readers outside the
exception entry test only 0x100/0x200.

R5900 facts: Status IM0/IM1 are not writable (measured: writable mask 0x00879c00). Cause IP0/IP1: not measured;
the EE manual lists only IP2, IP3, IP7 [memory]. **If Cause bits 8/9 do not latch, NT never gets an APC or a
DPC by interrupt.** DPCs from ISRs still run through the exit polling, and the idle loop polls DPCs, but
kernel APCs (I/O completion), reschedule requests from thread level, and user APCs would stall. This is a
blocking problem. **[measure M1]**.

Proposed emulation (works even if Cause IP0/IP1 do not exist; patch group D, 36 words):
1. Virtual soft-interrupt word V at PCR+0xff8 (bits 8/9 only).
2. Every `mfc0 rX,Cause` at the 18 sites -> `lw rX,-8(zero)` (1:1 word).
3. Every `mtc0 rX,Cause` at the 18 sites -> `teq zero,zero,0x3c0+rX` (1:1 word, Trap exception). None of the 36
   words is in a delay slot [seen, mkpatches.py]. The 0x180 stub recognises the code, does
   `V = rX & 0x300`, EPC += 4, and arms or disarms a carrier interrupt.
4. Carrier: Count/Compare (IP7). Arm: `Compare = Count + small`; disarm: rewrite Compare. The HAL then uses
   EE timers on INTC for the clock and profile, and puts IM7 in `IrqlTable[0]` and `[1]` only.
5. 0x200 stub on IP7: if `(V & 0x200 && CurrentIrql < 2) || (V & 0x100 && CurrentIrql < 1)`: enter NT's
   handler with `Cause image = (Cause & ~0x8000) | V`, so KiInterruptException finds IRQL 1/2 with the stock
   tables. Else clear IM7 in Status and `eret`; the next IRQL lowering writes IM7 back and the carrier fires
   again. If V == 0: disarm and `eret`.
6. The Cause image must reach NT's `t7`: in the HAL copy (option A) edit +0xb4; with option B patch 0xeb40c
   to `lw t7,-16(zero)` (PCR+0xff0) and let both stubs store the image there.

Cost: one Trap per request or clear, one IP7 interrupt per delivery, sometimes one spurious IP7.

---

## Q5. TLB handling

KiTbMiss 3.x [seen 0xb1914-0xb1948, `ntdis.py KiTbMiss`]: 14 words (0x38 bytes), fits below 0x80.
```
mfc0 k0,Context ; mfc0 k1,BadVAddr ; sra k0,k0,1 ; mtc0 k0,TagLo ; lw k1,0(k0) ; lw k0,4(k0)
mtc0 k1,EntryLo0 ; mtc0 k0,EntryLo1 ; nop ; tlbwr ; nop ; nop ; mtc0 zero,TagLo ; eret
```
- Context: KiSystemBegin writes PTEBase = 0x80000000 [seen 0x12268c]. `Context>>1` (arithmetic) =
  `0xC0000000 + VPN2*8` = the PTE pair in the self-mapped page table at 0xC0000000.
- The PTE words go to EntryLo **unchanged**. NT PTE layout = EntryLo layout for bits 0-29: G(0), V(1), D(2),
  C(3-5), PFN(6-29) [seen: KiSystemBegin builds `PFN<<6 | G | V | D | (Config&7)<<3`, 0x1226f0-0x122718].
  Bits 30/31 are software bits: `MmProtectToPteMask` [seen data 0x100350]: READWRITE -> 0x40000000 (Write),
  WRITECOPY -> 0xc0000000 (Write + CopyOnWrite), NOCACHE -> C=2 (0x10). Invalid PTEs (paging file, prototype)
  also use high bits [memory].
- **R5900 conflict**: EntryLo0 bit 31 is the scratchpad bit (measured writable). A valid copy-on-write PTE in
  an even page maps the 16 KB scratchpad instead of RAM. This breaks every copy-on-write page (DLL data,
  forked sections). Bit 30 and EntryLo1 bit 31: unknown [measure M4].
- Writers of EntryLo from PTEs [seen]: KiTbMiss, KiGeneralException nested path (PDE pair), KeFillEntryTb
  (callers: MmAccessFault x5, MiAddValidPageToWorkingSet, MiSetDirtyBit, MiCheckPdeForPagedPool,
  MiInitMachineDependent), KeFillLargeEntryTb, KeFillFixedEntryTb, SwapContext 0xa2650 and KiSwapProcess
  (process PDE pair, has the Write bit). Fix: our refill handler masks bits 31:30 (HAL, option A; or the
  19-word rewrite in group G); KeFillEntryTb/KeFillLargeEntryTb/KeFillFixedEntryTb use their spare `nop`
  slots (group E). SwapContext/KiSwapProcess have no spare slot: they are fine only if bit 30 is ignored
  by the R5900 [measure M4].
- Page size: 4 KB, `PageMask = 0` [seen 0x122690]; KeFillLargeEntryTb sets other masks for one wired entry.
- C field: `Config & 7` = 3 on the console (cached write-back on the R5900 too); uncached = 2. Fine.
- Wired = 5 [seen 0x1226a0]. Entries [seen]: 0 = pair 0xFFFFE000 (PcrPage2, user shared data) /
  0xFFFFF000 (PCR), G|V|D; 1 = 0x7FFFE000/0x7FFFF000, same pages, G|V (user read-only view); 2 = 0xC0300000
  (page directory, PdrPage and PdrPage+1), V|D, not global, rewritten by SwapContext with the process ASID;
  3 = KeFillLargeEntryTb (`li a3,3`, 0xb4074); 4 = HAL (HALFXS maps 0xFFFFC000 with index 4).
- `KeNumberTbEntries = 48` (64 if R10000) [seen 0x1226cc-0x1226d4], `KeNumberProcessIds = 256` [seen 0x1226d8].
  Both match the R5900. KiFlushRandomTb flushes Wired..47 [seen 0xaf294].
- Invalidation writes `EntryHi = 0x80000000 | ASID`, EntryLo = 0, for every flushed entry [seen 0xaf2c8-0xaf2ec,
  0xc33bc-0xc33d4]: many entries get the same VPN2 (KSEG0, never looked up). [measure M9].
- TLBP use: KeFillEntryTb, KiFlushSingleTb, KiFlushMultipleTb, KiProbeEntryTb, general handler. Measured fine.
- ASID: 8 bits, managed in PCR+0x5a8 by SwapContext [seen 0xa2618-0xa2640]. Measured fine.
- **Vector 0x80**: KiXTbMiss 3.x (0x58 bytes) is copied there. On the R5900 this address is the performance
  counter vector [memory]. KiXTbMiss is never reached as a TLB vector (no UX/KX). It runs only if a counter
  exception happens. The firmware must leave the counters off. Not a problem.
- **XContext**: `dmfc0 k1,XContext` in KiXTbMiss (0xbc920, 0xbc978) and KiInvalidUserAddress (0xf4ff4; it is
  reached only from KiXTbMiss, seen xref). Dead code on the R5900. No problem.
- No `dmtc0` anywhere. No 64-bit EntryLo writes.

---

## Q6. PRId, Config and other CP0 state in KiSystemBegin

| item | where [seen] | used for | state on the console |
|---|---|---|---|
| PRId (`mfc0 s8`) | 0x122688 | TLB handler variant (Q1); R10000 checks (Reg21 write, 64 TB entries); `PCR+0x4bc`; KiInitializeKernel sets KeProcessorLevel = PRId>>8 (0x2e = 46) and KeProcessorRevision = PRId&0xff (0x43) [0x123afc-0x123b7c] | harmless for the kernel. User mode sees ProcessorLevel 46. Optional spoof: the HAL writes `PCR+0x4bc = 0x0440` in HalInitializeProcessor, which runs before 0x123b24. No patch. |
| Config (`mfc0 s7`) | 0x122684 | `K0 = Config&7` -> PCR+0x4dc, `K0<<3` -> PCR+0x518 (PTE cache field for MM and HAL), raw Config -> PCR+0x520 | K0 = 3. Harmless. |
| Context = 0x80000000 | 0x12268c | refill (Q5) | measured correct |
| PageMask = 0, TagLo = 0 | 0x122690, 0x122694 | 4 KB pages, refill flag | TagLo [measure M3] |
| WatchLo = WatchHi = 0 | 0x122698, 0x12269c | disable watch | **regs 18/19 read as Config on the R5900**; if the write goes to Config, Config becomes 0 (K0 and cache enables) [measure M2]. Patch to `nop` (group B). |
| Reg21 = 0xf000 | 0x1226b8 | R10000 FrameMask, only if PRId impl = 9 | not executed |
| Wired = 5 | 0x1226a0 | Q5 | fine |
| FCR31 = 0 (`ctc1 zero`) | 0x1229a4 | FP state | fine |
| Count = 0, Compare = 0 | 0x1229a8, 0x1229ac | - | Count == Compare at once: IP7 pending from boot. The HAL must write Compare before it enables IM7. |
| cache sizes | loader block +0x60..+0x6c (L1), +0x80..+0x8c (L2) -> PCR+0x484..0x4a0; fill sizes -> PCR+0x4b0/0x4b8 [0x122778-0x1227ec] | HAL sweeps, DMA alignment | the firmware/osloader must give the R5900 values (I 16 KB/64 B, D 8 KB/64 B, no L2 [memory]) |

---

## Q7. 64-bit use

- `ld`/`sd` of integer registers in trap frames, context records, and 7259 other 64-bit integer
  instructions (report class 3). The R5900 has them (MIPS III). No problem.
- `dmfc0`: 5 words, all in KiXTbMiss / KiInvalidUserAddress (XContext, BadVAddr, EPC). Dead code. No `dmtc0`.
- `lld`/`scd`: 16 words (64-bit interlocked: ExInterlockedAddLargeStatistic, ExpInterlockedCompareExchange64,
  SList push/pop, KiIpiProcessRequests). Reserved Instruction on the R5900 (measured): emulate.
- KX/SX/UX: only in the user PSR constants (ignored by the R5900). No code depends on 64-bit addresses;
  the only 64-bit-address code is KiXTbMiss (dead).
- `dmult(u)`/`ddiv(u)`: Q9.

---

## Q8. Floating point in the kernel

FP loads/stores per function [seen, counts of `sdc1`/`ldc1`]:

| path | words | traps per event (each `sdc1`/`ldc1` = 1 RI) |
|---|---|---|
| context switch: SwapContext 0xa25c0 (6 sdc1 f20-f30) + SwapFromIdle 0xa26a8 (6 ldc1) | 12 | 12 per switch |
| exception (not interrupt, not syscall): KiGeneralException +0x1ec (10 sdc1) + KiAlternateExit (10 ldc1) | 20 | 20 per page fault / TLB invalid / modified |
| ... dispatched as exception: KiExceptionDispatch (6 sdc1) + KiExceptionExit (6 ldc1) | 12 | +12 |
| software interrupt (IRQL 1/2): KiInterruptException + KiSave/RestoreVolatileFloatState | 20 | 20 per APC/DPC interrupt |
| device interrupt exit with DPC pending: KiSwitchStacks 0xa67ec + restore | 20 | 20 |
| KiApcInterrupt from user mode (6 sdc1) + exit | 12 | 12 |
| KiCallUserMode (6) / NtCallbackReturn (6) (win32k callbacks) | 12 | 12 per callback |
| NtContinue, NtRaiseException (6 each), RtlCaptureContext (16), RtlpRestoreContext (22+6) | - | per SEH unwind |
| system call | 0 | 0 |

14 of these are in branch delay slots (e.g. `jal KiSaveVolatileFloatState` with `sdc1 $f0` in the slot), so the
emulator must emulate the branch too.

FP arithmetic in the kernel: `__ull_divrem_5353` (add.d, mul.d, div.d, cvt.d.w, dmtc1, dmfc1) is only called by
`__ull_div/__ll_div/__ull_rem/__ll_rem`, which have no direct callers [seen xref]; KiSquareRootSingle/Double
(sqrt.s/sqrt.d) are only called by KiEmulateFloating [seen xref]. So no hot FP arithmetic.

KiEmulateFloating (0xc5b50): a full IEEE single/double emulator. It is called only from KiDispatchException for
exception code 0xc0000092 (from ExcCode 15) [seen 0xd4bf8]. It uses the FP registers saved in the trap and
exception frames and `TrapFrame->Fsr` in R4000 format. KiEmulateBranch is called by KiEmulateFloating and
KiEmulateReference for faults in delay slots. KiEmulateReference handles misaligned references
(STATUS_DATATYPE_MISALIGNMENT path, 3 calls). **Reuse**: possible in theory (route an RI on a COP1 instruction
to the ExcCode-15 path), but each emulated instruction would cost the full exception path (about 32 nested
FP traps plus KiDispatchException), and TF.Fsr would hold the R5900 FCR31 format (bit 0 reads 1 = RM
"toward zero", bit 24 = FS). **Bypass it**: our own emulator in the 0x180 stub.

FCR31 (`cfc1`/`ctc1 $31`) [seen]: save at KiGeneralException +0x110; restore from TF.Fsr at KiSwitchStacks
0xa6770, KiAlternateExit 0xa6934, KiInterruptExit 0xb0a08, KiSystemServiceExit 0xedee0, KiCallUserMode 0xc258c,
NtCallbackReturn 0xbd124, RtlpRestoreContext 0xf6148; zero at KiThreadStartup 0xb24ac and KiSystemBegin 0x1229a4;
read by RtlCaptureContext 0xc48d4; interpreted only by KiFloatingException (`& 0xfffc0fff`), KiDispatchException
after emulation, KiSquareRoot* and __ull_divrem_5353 (dead or unreachable). Expected layout: R4000 (RM 1:0,
flags 6:2, enables 11:7, cause 17:12, C 23, FS 24). A plain save/restore of the R5900 value is harmless. For a
full-IEEE design the virtual FCR31 must not go through the hardware register: patch group F (23 words, optional)
moves it to PCR+0xff4.

---

## Q9. DMULT/DDIV and LL/SC

DMULT/DDIV (5, none in a delay slot) [report class 2, seen]: xHalIoReadPartitionTable 0x4c2e4 (disk mount),
RtlEnlargedUnsignedDivide 0xad190 (time/driver math), **KiComputeTimerTableIndex 0xbf718** (every timer insert:
KeSetTimer, waits with timeout), _output 0xcffb4 / _woutput 0xd0908 (sprintf, DbgPrint). All normal reachable code.

LL/SC: 439 words in 108 functions. Typical shape [seen ObfReferenceObject 0xa94d4, KeUpdateRunTime 0xb6e7c]:
```
ll t8,0(t7) ; addiu t8,t8,1 ; sc t8,0(t7) ; beqzl t8,back ; ll t8,0(t7)   (retry ll in the likely slot)
```
With emulation the `sc` always succeeds, so one operation = 2 traps (ll + sc).

Hot candidates (calls per common event):
- **KeUpdateRunTime** (1 pair per clock tick).
- **ObfDereferenceObject** (696 call sites), ObfReferenceObject, ObReferenceObjectByHandle (every handle-based
  system call), **IofCompleteRequest** (every IRP), ExAcquire/ReleaseFastMutex(+Unsafe) (file systems),
  NtReadFile/NtWriteFile/NtWaitForMultipleObjects, ExInterlocked* list functions (drivers).
- KiComputeTimerTableIndex (dmultu) on every timed wait.

In-place rewrite (later, performance): plain `lw`/`sw` is **not** safe even on one CPU: an interrupt, DPC or APC
between them can update the same word (reference counts are changed at raised IRQL too). Safe form:
"restartable sequences": rewrite `ll`->`lw`, `sc`->`sw`, the retry branch and its slot -> `nop`, and register the
range [lw, sw] in a table. The 0x180/0x200 stubs set EPC back to the `lw` when an exception or interrupt hits
inside a registered range. The window has no other stores, so a restart is safe; a fault on the `sw` also restarts
correctly. Check each site: the retry slot `ll` sometimes reloads a register that is used later (e.g.
ExMipsInterlockedIncrementLong uses t1 after the loop), so the slot must become `nop`, not stay. Start with
KeUpdateRunTime, ObfReferenceObject/ObfDereferenceObject, IofCompleteRequest, ExAcquire/ReleaseFastMutex.
Drivers and user mode code have their own inline LL/SC (MIPS NT compilers inline InterlockedIncrement), so the
trap path stays necessary.

---

## Q10. What the kernel expects from the HAL and the loader

HAL imports by NTOSKRNL (43, IAT at 0x102c0) [seen]:
- Init and CPU: HalInitSystem (from ExpInitializeExecutive x2, Phase1Initialization), HalInitializeProcessor
  (first call in KiInitializeKernel), HalAllProcessorsStarted, HalProcessorIdle (idle loop), HalReturnToFirmware.
- Cache/TB: HalSweepDcache, HalSweepIcache (also called twice by KiSystemBegin), HalSweepDcacheRange,
  HalSweepIcacheRange, HalFlushIoBuffers, HalChangeColorPage, HalZeroPage, KeFlushWriteBuffer.
- Interrupts and time: HalEnableSystemInterrupt, HalDisableSystemInterrupt, HalGetInterruptVector,
  HalSetTimeIncrement, HalSetProfileInterval, HalStartProfileInterrupt, HalStopProfileInterrupt,
  KeQueryPerformanceCounter, KeStallExecutionProcessor, HalQueryRealTimeClock, HalSetRealTimeClock.
- Display: HalDisplayString, HalQueryDisplayParameters, HalSetDisplayParameters.
- Bus/DMA: HalTranslateBusAddress, HalAdjustResourceList, HalAllocateAdapterChannel, HalAllocateCommonBuffer,
  HalGetDmaAlignmentRequirement, HalReportResourceUsage.
- Firmware env: HalGetEnvironmentVariable, HalSetEnvironmentVariable.
- Disk: IoAssignDriveLetters, IoReadPartitionTable (implemented in the HAL).
- Kernel debugger port: KdPortInitialize, KdPortGetByte, KdPortPollByte, KdPortPutByte, KdPortSave, KdPortRestore.

Kernel exports the HAL uses (HALFXS, 63) include KeUpdateSystemTime, KeProfileInterrupt, KeFillFixedEntryTb,
KeFlushCurrentTb, KeSetCacheErrorRoutine, KeNumberTbEntries, KeNumberProcessIds, KeSetTimeIncrement,
KeConnectInterrupt, MmMapIoSpace, HalDispatchTable.

HAL duties found in the kernel: fill PCR+0x4e0 and PCR+0x500 (IRQL tables), InterruptRoutine entries,
PCR+0x4cc StallScaleFactor (kernel sets 50 as default), set the cache error routine (KeSetCacheErrorRoutine
writes `0xA0000400`).

LOADER_PARAMETER_BLOCK fields read by KiSystemBegin/KiInitializeKernel [seen]; names [memory, NT4 arc.h]:

| offset | name | use |
|---|---|---|
| 0x18 | KernelStack | boot sp, PCR+0x5cc InitialStack, +0x5d0 = -12 KB StackLimit |
| 0x1c | Prcb | processor number (Prcb+0x10), PCR+0x4a4 |
| 0x20 / 0x24 | Process / Thread | idle process/thread, PCR+0x514 CurrentThread |
| 0x5c | u.Mips.InterruptStack | PCR+0x5c0 |
| 0x60-0x6c | FirstLevel D/I cache size and fill size | PCR+0x484..0x490 |
| 0x70 | GpBase | gp (boot), PCR+0x5f0 |
| 0x74 | PanicStack | PCR+0x5c4 |
| 0x78 | PcrPage (PFN) | TLB entries 0/1 odd page; Prcb+0x1c |
| 0x7c | PdrPage (PFN) | TLB entry 2, PDE self-map at 0xC0300C00/0xC0300C04 |
| 0x80-0x8c | SecondLevel D/I cache size and fill size | PCR+0x494..0x4a0 (0 = none) |
| 0x90 | PcrPage2 (PFN) | TLB entries 0/1 even page (user shared data) |

Generic fields (memory descriptors, load order list, registry, NLS, ARC names, ConfigurationRoot) are read by
ExpInitializeExecutive, KdInitSystem and the executive, as on any NT4 platform. KiInitializeKernel also reads
`SYSTEM_BLOCK(0x80001000)->RestartBlock` (+0xc) into the PRCB [seen 0x123cac-0x123ce8].

ARC firmware calls (`tools/ntdis/arcvec.py`) [seen; index names from the ARC spec, memory]:
- osloader.exe: 9 GetPeer, 10 GetChild, 12 GetData, 18 Memory, 20 GetTime, 21 GetRelativeTime, 23 Open, 24 Close,
  25 Read, 26 ReadStatus, 27 Write, 28 Seek, 30 GetEnvironmentVariable, 34 FlushAllCaches. Also reads
  SYSTEM_BLOCK +0xc (RestartBlock) and +0x1c (FirmwareVectorLength).
- SETUPLDR: the same plus 5 Restart and 36 GetDisplayStatus.
- NTOSKRNL and both HALs: no firmware vector calls (HALFXS resets through the keyboard controller).
The scan follows straight-line code; an indirect use through a saved pointer would not show.

---

## Q11. Other R4000 assumptions

1. **Short-loop erratum** [memory, high risk]: GNU as has `-mfix-r5900`: "the short loop bug under certain
   conditions causes loops to execute only once or twice"; the fix keeps a `nop` in the delay slot of a branch
   that ends a loop of 6 instructions or fewer. NT is R4000 code. `shortloops.py` finds in NTOSKRNL [seen]:
   99 such loops with a filled delay slot (len 3-6) and 235 with a branch-likely, e.g. all four vector copy loops
   in KiSystemBegin, RtlMoveMemory, RtlFillMemory, KiFlushTb (`tools/ntdis/shortloops.py`). Drivers and user mode
   have the same pattern. If the erratum hits this silicon, in-place patching is not possible (each fix needs one
   more word). Our probe ELF was built with the ps2dev toolchain, which applies the fix, so it never tested this.
   **[measure M6], first priority.**
2. **CP0 hazards**: NT uses R4000 `nop` padding (3 after `mtc0 Status`, 2-3 around `tlbwi/tlbwr/tlbp`, 2 before
   `eret`) and no `sync.p`. cp0probe always used `sync.p`, so NT-style sequences are unmeasured. Danger: an
   interrupt taken after a "disable" `mtc0` inside a critical section, or a stale TLB entry. **[measure M7]**.
3. **CP0 registers 17/18/19**: reads give Config (measured). NT writes reg 17 (k1, every TLB-class general
   exception) and 18/19 (zero, boot). Write effect unmeasured **[measure M2]**; groups B and C remove all of them.
4. Cache error vector 0xA0000100 / pointer at 0xA0000400 = 0xBFC00300 [seen 0x122ad8, 0xc2a68]: on the R5900
   physical 0x100 is the debug exception vector [memory]; no cache error exception exists. KiCacheError jumps
   through 0xA0000400; the default target 0xBFC00300 is inside the PS2 boot ROM. Reached only by a debug
   exception (not used). The HAL can call KeSetCacheErrorRoutine with its own routine. Keep firmware stubs at
   0x200 shorter than 0x200 bytes so they do not cover 0x400.
5. ERL/ErrorEPC: NT never uses them [seen: no access in the kernel]. Free on the R5900 if level-2 exceptions
   stay off (possible k1 save slot, [measure M3]).
6. Count rate: the kernel does not use it; the HAL computes time (294.912 MHz measured).
7. Watch exception (23): unused, mapped to KiInvalidException. R5900 debug breakpoints are separate.
8. `break` codes: KiDispatchException turns break codes 6/7 (`0x6000d`, `0x7000d`, `0xa000d`) into integer
   overflow / divide-by-zero status [seen 0xd4c60-0xd4cc0]. The 0x180 stub must pass `break` unchanged.
9. FP exceptions: the R5900 has none; IEEE exception semantics exist only in the emulator.
10. R5900 128-bit GPRs: NT saves 64 bits. Only a problem if HAL, firmware or apps use MMI; keep them out.
11. Faults in delay slots: 145 LL/SC and 14 FP loads/stores are in delay slots; the emulator must emulate the
    branch (and the branch-likely rule).

## Not determined statically

- Whether the PCR page tail (0xff0-0xffc) is free: no access to PCR offsets above 0x5f4 exists in the kernel or
  in HALFXS/HALR94A (zero-based and 0xFFFFF000-based scans), but the exact KPCR size needs the NT4 DDK `ntmips.h`.
- R5900 behaviour listed as [measure] (M1-M11 in `kernel-patches.md`).
- KiEmulateFloating internals were not read in full (not needed if bypassed).
- NTKRNLMP.EXE, drivers and user mode were not analysed.
- Where osloader loads the kernel (the patched words have no relocations, except G3, see the patch list).
