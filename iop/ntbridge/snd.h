/* ntbridge sound ops (snd.c). */
#ifndef NTB_SND_H
#define NTB_SND_H

struct ntb_req;
struct ntb_rep;
int snd_op(struct ntb_req *q, struct ntb_rep *r, unsigned char *data);

#endif
