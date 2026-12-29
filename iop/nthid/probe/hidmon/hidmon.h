/* hidmon.irx RPC (probe only): EE <-> nthid API, as ntbridge will call it. */
#ifndef HIDMON_H
#define HIDMON_H
#define HIDMON_SID   0x4e54484du /* "MHTN" */
#define HM_INFO      0 /* reply: struct nthid_info */
#define HM_POLL      1 /* reply: struct hm_poll */
#define HM_SETLEDS   2 /* send: u32 LED bits */
#define HM_SETMODE   3 /* send: u32 NTHID_MODE_* */
#define HM_NAME      4 /* send: u32 device slot; reply: 64-byte text */
#define HM_DYNAMIC   5 /* reply: struct hm_dyn (QueryLibraryEntryTable path) */
#define HM_MAXKEYS   96

struct hm_poll {
	unsigned int nkeys, changed, buttons, lib;
	int dx, dy, wheel, pad;
	unsigned char keys[HM_MAXKEYS];
};

struct hm_dyn {
	unsigned int found, version, nif, pad;
};
#endif
