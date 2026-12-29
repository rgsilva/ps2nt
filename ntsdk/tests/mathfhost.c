/* Host test of urt/mathf.c against the host libm (double): max relative errors; floor/ceil exact. */
#include <stdio.h>
#include <math.h>
#define sinf my_sinf
#define cosf my_cosf
#define tanf my_tanf
#define atanf my_atanf
#define atan2f my_atan2f
#define floorf my_floorf
#define ceilf my_ceilf
#define fmodf my_fmodf
#define logf my_logf
#define expf my_expf
#define powf my_powf
#define sqrtf my_sqrtf
#define fabsf my_fabsf
#define sincosf my_sincosf
#include "../urt/mathf.c"
#undef sinf
#undef cosf
#undef tanf
#undef atanf
#undef atan2f
#undef floorf
#undef ceilf
#undef logf
#undef expf
#undef powf
static double maxe[8];
static void chk(int i, double got, double want, double scale){ double e=fabs(got-want)/(fabs(want)>scale?fabs(want):scale); if(e>maxe[i]) maxe[i]=e;}
int main(){
  for (double x=-2000; x<2000; x+=0.00137){ float f=x; chk(0,my_sinf(f),sin((double)f),1e-3); chk(1,my_cosf(f),cos((double)f),1e-3); }
  for (double x=-1.5; x<1.5; x+=0.0001){ float f=x; chk(2,my_tanf(f),tan((double)f),1e-3);}
  for (double x=-1000; x<1000; x+=0.001){ float f=x; chk(3,my_atanf(f),atan((double)f),1e-6); chk(4,my_atan2f(f,0.7f),atan2((double)f,0.7),1e-6); chk(4,my_atan2f(-0.3f,f),atan2(-0.3,(double)f),1e-6); }
  for (double x=-100000; x<100000; x+=0.37){ float f=x; if(my_floorf(f)!=floorf(f)||my_ceilf(f)!=ceilf(f)) {printf("floor/ceil bad %g\n",f);return 1;} }
  for (double x=0.001; x<1000; x*=1.0003){ float f=x; chk(5,my_logf(f),log((double)f),1); chk(6,my_powf(f,0.8f),pow((double)f,0.8),1e-30); }
  for (double x=-80; x<80; x+=0.001){ float f=x; chk(7,my_expf(f),exp((double)f),1e-30);}
  const char*n[]={"sin","cos","tan","atan","atan2","log","pow","exp"};
  for(int i=0;i<8;i++) printf("%s max rel err %.3g\n",n[i],maxe[i]);
}
