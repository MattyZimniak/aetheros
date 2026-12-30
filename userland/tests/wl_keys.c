/* AetherOS — keys typed as a keyboard would (test helper). SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _DEFAULT_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"
#include <linux/input-event-codes.h>
#include <string.h>
#include <unistd.h>
int aeth_display_test(const struct dmsg *m);
static void k(int c,int d){ struct dmsg m={.type=DM_INJECT_KEY,.a=c,.b=d}; aeth_display_test(&m); usleep(20000);}
int main(int argc,char**argv){ aeth_intuition_open();
 for(char*p=argv[1];*p;p++){ int c=0, sh=0, ag=0; char ch=*p;
  const char *l="abcdefghijklmnopqrstuvwxyz"; static const int codes[]={KEY_A,KEY_B,KEY_C,KEY_D,KEY_E,KEY_F,KEY_G,KEY_H,KEY_I,KEY_J,KEY_K,KEY_L,KEY_M,KEY_N,KEY_O,KEY_P,KEY_Q,KEY_R,KEY_S,KEY_T,KEY_U,KEY_V,KEY_W,KEY_X,KEY_Y,KEY_Z};
  if(ch>='A'&&ch<='Z'){sh=1;ch+=32;}
  if(strchr(l,ch)) c=codes[ch-'a'];
  else if(ch==' ') c=KEY_SPACE; else if(ch=='\n') c=KEY_ENTER; else if(ch=='.') c=KEY_DOT; else if(ch=='-') c=KEY_MINUS; else if(ch==':'){c=KEY_SEMICOLON;sh=1;} else if(ch=='/') c=KEY_SLASH; else if(ch>='0'&&ch<='9') c=ch=='0'?KEY_0:KEY_1+(ch-'1');
  else if(ch=='@'){c=KEY_Z;ag=1;} /* AltGr+z = ż */
  else if(ch=='#'){c=KEY_L;ag=1;} /* AltGr+l = ł */
  if(sh)k(KEY_LEFTSHIFT,1); if(ag)k(KEY_RIGHTALT,1); k(c,1); k(c,0); if(ag)k(KEY_RIGHTALT,0); if(sh)k(KEY_LEFTSHIFT,0);}
 return 0;}
