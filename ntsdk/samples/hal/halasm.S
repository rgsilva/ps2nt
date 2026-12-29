/* Skeleton HAL routines in assembly (reorder mode: GAS fills delay slots and applies the
 * R5900 short-loop fix). */
	.text

	.globl	KeFlushWriteBuffer
	.ent	KeFlushWriteBuffer
	.type	KeFlushWriteBuffer, @function
KeFlushWriteBuffer:
	sync
	jr	$31
	.end	KeFlushWriteBuffer
	.size	KeFlushWriteBuffer, . - KeFlushWriteBuffer

/* Cache sweeps: stubs. A real HAL walks the caches with CACHE and sync.l/sync.p. */
	.globl	HalSweepDcache
	.ent	HalSweepDcache
	.type	HalSweepDcache, @function
HalSweepDcache:
	sync
	jr	$31
	.end	HalSweepDcache
	.size	HalSweepDcache, . - HalSweepDcache

	.globl	HalSweepIcache
	.ent	HalSweepIcache
	.type	HalSweepIcache, @function
HalSweepIcache:
	sync
	jr	$31
	.end	HalSweepIcache
	.size	HalSweepIcache, . - HalSweepIcache
