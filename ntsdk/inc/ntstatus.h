/* NTSTATUS values used by ps2nt code. Values are the standard NT codes.
 * [seen ADDR] = the value is used at that address of NTOSKRNL.EXE for that meaning. */
#ifndef NTSDK_NTSTATUS_H
#define NTSDK_NTSTATUS_H

#define STATUS_SUCCESS                  ((NTSTATUS)0x00000000L)
#define STATUS_PENDING                  ((NTSTATUS)0x00000103L)
#define STATUS_UNSUCCESSFUL             ((NTSTATUS)0xC0000001L)
#define STATUS_NOT_IMPLEMENTED          ((NTSTATUS)0xC0000002L)
#define STATUS_INVALID_PARAMETER        ((NTSTATUS)0xC000000DL)
#define STATUS_NO_SUCH_DEVICE           ((NTSTATUS)0xC000000EL)
#define STATUS_INVALID_DEVICE_REQUEST   ((NTSTATUS)0xC0000010L)
#define STATUS_CONFLICTING_ADDRESSES    ((NTSTATUS)0xC0000018L) /* [seen 0x42244, LdrRelocateImage arg] */
#define STATUS_BUFFER_TOO_SMALL         ((NTSTATUS)0xC0000023L)
#define STATUS_SHARING_VIOLATION        ((NTSTATUS)0xC0000043L) /* checked against the DDK header (NTSTATUS.H) */
#define STATUS_OBJECT_NAME_NOT_FOUND    ((NTSTATUS)0xC0000034L)
#define STATUS_PROCEDURE_NOT_FOUND      ((NTSTATUS)0xC000007AL) /* [seen 0x62db0, bound import] */
#define STATUS_INVALID_IMAGE_FORMAT     ((NTSTATUS)0xC000007BL) /* [seen 0x42238, LdrRelocateImage arg] */
#define STATUS_INSUFFICIENT_RESOURCES   ((NTSTATUS)0xC000009AL)
#define STATUS_DEVICE_DATA_ERROR        ((NTSTATUS)0xC000009CL) /* checked against the DDK header (NTSTATUS.H) */
#define STATUS_DEVICE_NOT_CONNECTED     ((NTSTATUS)0xC000009DL)
#define STATUS_NOT_SUPPORTED            ((NTSTATUS)0xC00000BBL)
#define STATUS_IMAGE_CHECKSUM_MISMATCH  ((NTSTATUS)0xC0000221L) /* [seen 0x6ced0, MmCheckSystemImage] */
#define STATUS_DRIVER_ENTRYPOINT_NOT_FOUND ((NTSTATUS)0xC0000263L) /* [seen 0x63084, imported image has no export table] */

/* ARC_STATUS (firmware calls, HalGet/SetEnvironmentVariable). Values from the ARC
 * specification [memory]; osloader BlLoadImage returns 4 for a bad image [seen 0x80604aa4]. */
#define ESUCCESS 0
#define E2BIG    1
#define EACCES   2
#define EAGAIN   3
#define EBADF    4
#define EBUSY    5
#define EFAULT   6
#define EINVAL   7
#define EIO      8
#define EISDIR   9
#define EMFILE   10
#define EMLINK   11
#define ENAMETOOLONG 12
#define ENODEV   13
#define ENOENT   14
#define ENOEXEC  15
#define ENOMEM   16
#define ENOSPC   17

#endif
