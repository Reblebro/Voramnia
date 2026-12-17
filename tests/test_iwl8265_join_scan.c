#include "iwl8265_scan.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static const uint8_t rsn[20]={1,0, 0,15,172,4, 1,0, 0,15,172,4, 1,0, 0,15,172,2, 0,0};
static size_t beacon_make(uint8_t*out,const uint8_t*ssid,unsigned slen,unsigned channel,
                          int privacy,const uint8_t*ie,size_t ielen,int dup){
 memset(out,0,256);
 out[0]=0x80;out[16]=2;out[21]=1;
 w16(out+34,privacy?0x0411:0x0401);
 size_t at=36;
 out[at++]=0;out[at++]=(uint8_t)slen;
 if(slen)memcpy(out+at,ssid,slen);
 at+=slen;
 out[at++]=3;out[at++]=1;out[at++]=channel;
 if(ie&&ielen){
  out[at++]=48;out[at++]=(uint8_t)ielen;memcpy(out+at,ie,ielen);at+=ielen;
  if(dup){
   out[at++]=48;out[at++]=(uint8_t)ielen;memcpy(out+at,ie,ielen);at+=ielen;
  }
 }
 return at;
}
static void entry(struct iwl8265_scan_survey*s,const uint8_t*ssid,size_t slen,
                  unsigned channel,int privacy,int wpa2,uint8_t tag){
 struct iwl8265_scan_beacon*b=&s->entries[s->count++];
 memset(b,0,sizeof *b);
 b->bssid[0]=0x02;b->bssid[1]=0x40;b->bssid[5]=tag;
 b->ssid_len=(uint8_t)slen;memcpy(b->ssid,ssid,slen);
 b->channel=(uint8_t)channel;b->privacy=(uint8_t)privacy;b->wpa2=(uint8_t)wpa2;
}
int main(void){
 struct iwl8265_scan_request req={.channels=1ull<<5,.uid=1,.count=1};
 uint8_t frame[256];struct iwl8265_scan_beacon ap;
 const uint8_t ssid[9]="Vora-Test";
 /* Valid WPA2-PSK CCMP RSN IE survives passive beacon parsing. */
 w16(req.bytes+4,req.uid); /* not needed by parser, keeps request shape valid enough */
 size_t blen=beacon_make(frame,ssid,sizeof ssid,6,1,rsn,sizeof rsn,0);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap));
 assert(ap.ssid_len==9&&!memcmp(ap.ssid,ssid,9)&&ap.privacy&&ap.channel==6&&ap.wpa2==1);
 /* Privacy without RSN is not WPA2. */
 blen=beacon_make(frame,ssid,sizeof ssid,6,1,0,0,0);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap)&&ap.privacy&&!ap.wpa2);
 /* Group TKIP, pairwise TKIP, and 802.1X AKM are rejected as WPA2-PSK CCMP. */
 uint8_t bad[20];
 memcpy(bad,rsn,sizeof bad);bad[5]=2;
 blen=beacon_make(frame,ssid,sizeof ssid,6,1,bad,sizeof bad,0);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap)&&ap.privacy&&!ap.wpa2);
 memcpy(bad,rsn,sizeof bad);bad[11]=2;
 blen=beacon_make(frame,ssid,sizeof ssid,6,1,bad,sizeof bad,0);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap)&&!ap.wpa2);
 memcpy(bad,rsn,sizeof bad);bad[17]=1;
 blen=beacon_make(frame,ssid,sizeof ssid,6,1,bad,sizeof bad,0);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap)&&!ap.wpa2);
 memcpy(bad,rsn,sizeof bad);bad[0]=2;
 blen=beacon_make(frame,ssid,sizeof ssid,6,1,bad,sizeof bad,0);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap)&&!ap.wpa2);
 /* Truncated and duplicate RSN IEs never mark the network usable. */
 blen=beacon_make(frame,ssid,sizeof ssid,6,1,rsn,10,0);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap)&&!ap.wpa2);
 blen=beacon_make(frame,ssid,sizeof ssid,6,1,rsn,sizeof rsn,1);
 assert(iwl8265_scan_read_beacon(&req,6,frame,blen,&ap)&&!ap.wpa2);

 struct iwl8265_scan_survey s={0};
 struct iwl8265_scan_target target;
 enum iwl8265_scan_match match=IWL_SCAN_MATCH_WPA2;
 /* Pending survey is never selectable. */
 assert(!iwl8265_scan_select(&s,ssid,9,&target,&match));
 s.phase=IWL_SCAN_DONE;
 assert(iwl8265_scan_select(&s,ssid,9,&target,&match)&&match==IWL_SCAN_MATCH_NONE);
 entry(&s,(const uint8_t*)"OtherNet",8,1,1,1,1);
 assert(iwl8265_scan_select(&s,ssid,9,&target,&match)&&match==IWL_SCAN_MATCH_NONE);
 entry(&s,ssid,9,6,1,0,2); /* open/WPA1 network of the same name */
 assert(iwl8265_scan_select(&s,ssid,9,&target,&match)&&match==IWL_SCAN_MATCH_NOT_WPA2);
 entry(&s,ssid,9,11,1,1,3); /* matching WPA2 entry is preferred */
 assert(iwl8265_scan_select(&s,ssid,9,&target,&match)&&match==IWL_SCAN_MATCH_WPA2);
 assert(target.channel==11&&target.bssid[5]==3&&target.bssid[0]==0x02);
 /* Exact SSID prefix/extra length must not match. */
 assert(iwl8265_scan_select(&s,ssid,8,&target,&match)&&match==IWL_SCAN_MATCH_NONE);
 uint8_t other[10]="Vora-TestX";
 assert(iwl8265_scan_select(&s,other,10,&target,&match)&&match==IWL_SCAN_MATCH_NONE);
 /* Zero MAC or zero channel is not a usable target. */
 struct iwl8265_scan_survey z={.phase=IWL_SCAN_DONE};
 entry(&z,ssid,9,6,1,1,4);memset(z.entries[0].bssid,0,6);
 assert(iwl8265_scan_select(&z,ssid,9,&target,&match)&&match==IWL_SCAN_MATCH_NONE);
 memset(&z,0,sizeof z);z.phase=IWL_SCAN_DONE;
 entry(&z,ssid,9,6,1,1,5);z.entries[0].channel=0;
 assert(iwl8265_scan_select(&z,ssid,9,&target,&match)&&match==IWL_SCAN_MATCH_NONE);
 z.count=IWL_SCAN_NETWORK_LIMIT+1;
 assert(!iwl8265_scan_select(&z,ssid,9,&target,&match));
 assert(!iwl8265_scan_select(&s,ssid,0,&target,&match));
 assert(!iwl8265_scan_select(&s,ssid,33,&target,&match));
 puts("PASS: passive beacon RSN IE enforces WPA2-PSK CCMP and survey selection matches locally");
 return 0;
}
