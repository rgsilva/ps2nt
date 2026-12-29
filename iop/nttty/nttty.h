/* nttty.irx: IOP printf capture. Exports (index into the table of QueryLibraryEntryTable("nttty")):
 *   4  int nttty_read(char *buf, int max)   bytes taken from the ring (oldest first)
 *   5  unsigned nttty_lost(void)             bytes dropped because the ring was full
 *   6  void nttty_rawputs(const char *s)     to the IOP tty, not into the ring */
#ifndef NTTTY_H
#define NTTTY_H
#define NTTTY_X_READ 4
#define NTTTY_X_LOST 5
#define NTTTY_X_RAWPUTS 6
#endif
