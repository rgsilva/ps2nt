/* Basic NT types for NT 4.0 MIPS kernel-mode code built with GCC (o32, little-endian).
 * Written for ps2nt from public knowledge of the NT interfaces. */
#ifndef NTSDK_NTDEF_H
#define NTSDK_NTDEF_H

#define IN
#define OUT
#define OPTIONAL
#define NTAPI
#define CONST const
#define VOID void
#define NULL ((void *)0)
#define TRUE 1
#define FALSE 0

#define NT_ASSERT_OFFSET(type, field, off) \
	_Static_assert(__builtin_offsetof(type, field) == (off), #type "." #field " offset")
#define NT_ASSERT_SIZE(type, size) _Static_assert(sizeof(type) == (size), #type " size")

typedef char CHAR, *PCHAR, *PSTR, CCHAR;
typedef const char *PCSTR;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef short SHORT, *PSHORT, CSHORT;
typedef unsigned short USHORT, *PUSHORT, WCHAR, *PWCHAR, *PWSTR;
typedef const unsigned short *PCWSTR;
typedef long LONG, *PLONG;
typedef unsigned long ULONG, *PULONG, KAFFINITY, *PKAFFINITY;
typedef int INT;
typedef unsigned int UINT;
typedef long long LONGLONG, *PLONGLONG;
typedef unsigned long long ULONGLONG, *PULONGLONG;
typedef void *PVOID, **PPVOID;
typedef LONG NTSTATUS, *PNTSTATUS;
typedef ULONG KSPIN_LOCK, *PKSPIN_LOCK;
typedef ULONG ACCESS_MASK;
typedef PVOID HANDLE, *PHANDLE;
typedef __SIZE_TYPE__ SIZE_T;
typedef LONG ARC_STATUS;

/* A union (not a scalar): the MIPS compiler passes it in an aligned register pair
 * (a0/a1 or a2/a3) or on the stack 8-aligned, and returns it through a hidden pointer in a0.
 * Seen: KeQueryPerformanceCounter call 0x21af8 (NTOSKRNL), IoMapTransfer 0x8001461c and
 * HalTranslateBusAddress 0x80013df4 (HALFXS). GCC o32 does the same for this union. */
typedef union _LARGE_INTEGER {
	struct {
		ULONG LowPart;
		LONG HighPart;
	} u;
	struct {
		ULONG LowPart;
		LONG HighPart;
	};
	LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

typedef union _ULARGE_INTEGER {
	struct {
		ULONG LowPart;
		ULONG HighPart;
	} u;
	struct {
		ULONG LowPart;
		ULONG HighPart;
	};
	ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;

typedef LARGE_INTEGER PHYSICAL_ADDRESS, *PPHYSICAL_ADDRESS;

typedef struct _LIST_ENTRY {
	struct _LIST_ENTRY *Flink;
	struct _LIST_ENTRY *Blink;
} LIST_ENTRY, *PLIST_ENTRY;

typedef struct _SINGLE_LIST_ENTRY {
	struct _SINGLE_LIST_ENTRY *Next;
} SINGLE_LIST_ENTRY, *PSINGLE_LIST_ENTRY;

typedef struct _STRING {
	USHORT Length;
	USHORT MaximumLength;
	PCHAR Buffer;
} STRING, *PSTRING, ANSI_STRING, *PANSI_STRING;

typedef struct _UNICODE_STRING {
	USHORT Length;
	USHORT MaximumLength;
	PWSTR Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

typedef struct _TIME_FIELDS {
	CSHORT Year;
	CSHORT Month;
	CSHORT Day;
	CSHORT Hour;
	CSHORT Minute;
	CSHORT Second;
	CSHORT Milliseconds;
	CSHORT Weekday;
} TIME_FIELDS, *PTIME_FIELDS;

#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define FIELD_OFFSET(type, field) ((LONG)__builtin_offsetof(type, field))
#define CONTAINING_RECORD(addr, type, field) ((type *)((PCHAR)(addr) - FIELD_OFFSET(type, field)))
#define ARRAYSIZE(a) (sizeof(a) / sizeof((a)[0]))

NT_ASSERT_SIZE(LARGE_INTEGER, 8);
_Static_assert(__alignof__(LARGE_INTEGER) == 8, "LARGE_INTEGER alignment");

/* Imports. A function import is called by its plain name: ntlink makes a thunk
 * (lui t0; lw t0; jr t0; nop: the same 4 words as the MS linker, seen HALFXS 0x8001637c).
 * A data import is reached through its IAT slot __imp_NAME, which holds the address of the
 * variable: NTIMPORT_DATA(ULONG, KeNumberTbEntries) declares the slot, NTDATA(KeNumberTbEntries)
 * is the variable. */
#define NTIMPORT_DATA(type, name) extern type *__imp_##name
#define NTDATA(name) (*__imp_##name)

#endif
