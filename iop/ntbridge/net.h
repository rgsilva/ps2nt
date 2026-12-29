/* ntbridge network ops (net.c). */
#ifndef NTB_NET_H
#define NTB_NET_H

struct ntb_req;
struct ntb_rep;
void say(const char *f, ...); /* ntbridge.c: printf and the log file, one line */
int net_op(struct ntb_req *q, struct ntb_rep *r, unsigned char *data);

#endif
