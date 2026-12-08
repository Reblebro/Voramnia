#include "uefi_relay_lab.h"
#include "usb_trial_menu.h"
#include "update_manifest.h"
/* UEFI 2.10 EFI_HTTP_PROTOCOL ABI. Deliberately unreachable in release builds. */
#ifndef VORAMNIA_RELAY_LAB
#error Relay laboratory code cannot be linked into a release
#endif
enum { BS_CREATE_EVENT=7, BS_CLOSE_EVENT=11, BS_FREE_POOL=6, BS_HANDLE_PROTOCOL=16,
       BS_STALL=28, BS_CONNECT=30, BS_LOCATE_HANDLES=36, BS_LOCATE_PROTOCOL=37, EVT_NOTIFY_SIGNAL=0x200,
       TPL_CALLBACK=8, HTTP_GET=0, HTTP_POST=1, HTTP_11=1, HTTP_OK=3 };
#define NOT_READY 0x8000000000000006ULL
#define TIMEOUT 0x8000000000000012ULL

struct http_v4 { uint8_t use_default, address[4], subnet[4]; uint16_t port; };
struct http_config { uint32_t version, timeout_ms; uint8_t ipv6; struct http_v4* node; };
struct http_request { uint32_t method; const uint16_t*url; };
struct http_response { uint32_t code; };
struct http_header { const char*name,*value; };
struct http_message { void *data; size_t count; struct http_header*headers; size_t size; void*body; };
struct http_token { handle event; status result; struct http_message* message; };
struct http {
 void* get_mode;
 status (*configure)(struct http*,struct http_config*);
 status (*request)(struct http*,struct http_token*);
 status (*cancel)(struct http*,struct http_token*);
 status (*response)(struct http*,struct http_token*);
 status (*poll)(struct http*);
};
struct binding {
 status (*create)(struct binding*,handle*);
 status (*destroy)(struct binding*,handle);
};
typedef status (*on_handle)(handle,const struct guid*,void**);
typedef status (*locate_handles)(unsigned,const struct guid*,void*,size_t*,handle**);
typedef status (*connect_controller)(handle,handle*,void*,uint8_t);
typedef status (*pci_read)(void*,unsigned,uint32_t,size_t,void*);
static const struct guid pci_io={0x4cf5b200,0x68b8,0x4ca5,{0x9e,0xec,0xb2,0x3e,0x3f,0x50,0x02,0x9a}};
typedef void (*notify)(handle,void*);
typedef status (*create_event)(uint32_t,size_t,notify,void*,handle*);
typedef status (*close_event)(handle);
typedef status (*stall_fn)(size_t);
typedef status (*free_pool)(void*);
_Static_assert(sizeof(struct http_v4)==12&&offsetof(struct http_v4,port)==10,"HTTPv4 ABI");
_Static_assert(sizeof(struct http_config)==24&&offsetof(struct http_config,node)==16,"HTTP config ABI");
_Static_assert(sizeof(struct http_message)==40&&offsetof(struct http_message,body)==32,"HTTP message ABI");
_Static_assert(sizeof(struct http_token)==24,"HTTP token ABI");
static struct guid http_binding={0xbdc8e6af,0xd9bc,0x4379,{0xa7,0x2a,0xe0,0xc4,0xe7,0x5d,0xae,0x1c}};
static const struct guid http_id={0x7a59b29b,0x910b,0x4171,{0x82,0x42,0xa8,0x5a,0x0d,0xf2,0x5b,0x5b}};
static void say(struct system_table*s,const uint16_t*t){
 if(s->conout&&s->conout->output)s->conout->output(s->conout,t);
}
static void tick(handle event,void*context){(void)event;*(volatile unsigned*)context=1;}
static volatile unsigned notified;
static struct http_token work;
static struct http_message request_msg,response_msg;
static struct http_request request_data;
static struct http_response response_data;
static char outgoing[112], incoming[64], body_len[5];
static struct http_header headers[]={
 {"Host","10.0.2.100:18080"},{"Connection","close"},
 {"Content-Type","text/plain"},{"Content-Length",body_len}
};

static void decimal(char*dst,unsigned n){
 char rev[4];unsigned i=0;
 do{rev[i++]=(char)('0'+n%10);n/=10;}while(n&&i<sizeof(rev));
 unsigned j=0;while(i)dst[j++]=rev[--i];dst[j]=0;
}
static size_t render(const struct boot_info*b){
 const char*t="VORA-RELAY-LAB/1\nPHASE=UEFI\nRSDP=0\nFADT=0\nPS2=0\nEFIKEY=0\nEFIPTR=0\n";
 unsigned f[]={b->acpi.rsdp_valid,b->acpi.fadt_valid,b->acpi.has_8042,b->firmware_keyboard,b->firmware_pointer};
 size_t i=0;unsigned j=0;
 for(;t[i]&&i<sizeof(outgoing);i++)
  outgoing[i]=(i&&t[i-1]=='='&&t[i]=='0'&&j<sizeof(f)/sizeof(f[0]))?(char)('0'+f[j++]):t[i];
 return i;
}
static status wait_for(struct boot_services*b,struct http*h){
 for(unsigned n=0;n<2500&&!notified;n++){
  h->poll(h);
  if(!notified)((stall_fn)b->fn[BS_STALL])(1000);
 }
 return notified?work.result:TIMEOUT;
}
static int exact(const char*a,size_t n,const char*b,size_t len){
 if(n!=len)return 0;
 for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;
 return 1;
}
static void fault(struct system_table*s,const uint16_t*stage,status code){
 uint16_t hex[21]={ '0','X' };
 for(int i=17;i>=2;i--){hex[i]=(uint16_t)"0123456789ABCDEF"[code&15];code>>=4;}
 hex[18]='\r';hex[19]='\n';
 say(s,stage);say(s,hex);
}
static int exchange(struct system_table*s,uint32_t method,const uint16_t*uri,size_t len,
                    const char*expected,size_t expected_len){
 struct boot_services*b=s->boot;
 struct binding*sb=0;struct http*h=0;handle child=0,event=0;
 int pass=0;
 status st=((locate_fn)b->fn[BS_LOCATE_PROTOCOL])(&http_binding,0,(void**)&sb);
 if(EFI_ERROR(st)||!sb){fault(s,L"VORA RELAY LAB: NO HTTP BINDING ",st);return 0;}
 st=sb->create(sb,&child);
 if(EFI_ERROR(st)||!child){fault(s,L"VORA RELAY LAB: NO HTTP CHILD ",st);return 0;}
 st=((on_handle)b->fn[BS_HANDLE_PROTOCOL])(child,&http_id,(void**)&h);
 if(EFI_ERROR(st)||!h){fault(s,L"VORA RELAY LAB: NO HTTP PROTOCOL ",st);goto out;}
 struct http_v4 v4={0,{10,0,2,15},{255,255,255,0},0};
 struct http_config conf={HTTP_11,1200,0,&v4};
 st=h->configure(h,&conf);
 if(EFI_ERROR(st)){fault(s,L"VORA RELAY LAB: CONFIGURE ",st);goto out;}
 st=((create_event)b->fn[BS_CREATE_EVENT])(EVT_NOTIFY_SIGNAL,TPL_CALLBACK,tick,(void*)&notified,&event);
 if(EFI_ERROR(st)||!event){fault(s,L"VORA RELAY LAB: EVENT ",st);goto out;}
 request_data.method=method;request_data.url=uri;
 decimal(body_len,(unsigned)len);
 request_msg.data=&request_data;request_msg.headers=headers;
 request_msg.count=len?4:2;request_msg.body=len?outgoing:0;request_msg.size=len;
 work.event=event;work.message=&request_msg;work.result=NOT_READY;notified=0;
 st=h->request(h,&work);
 if(!EFI_ERROR(st))st=wait_for(b,h);
 if(EFI_ERROR(st)){fault(s,L"VORA RELAY LAB: REQUEST ",st);goto out;}
 response_data.code=0;
 response_msg.data=&response_data;response_msg.count=0;response_msg.headers=0;
 response_msg.body=incoming;response_msg.size=sizeof(incoming);
 work.message=&response_msg;work.result=NOT_READY;notified=0;
 st=h->response(h,&work);
 if(!EFI_ERROR(st))st=wait_for(b,h);
 if(EFI_ERROR(st))fault(s,L"VORA RELAY LAB: RESPONSE ",st);
 else if(response_data.code!=HTTP_OK||response_msg.size!=expected_len||
         (expected&&!exact(incoming,response_msg.size,expected,expected_len)))
  fault(s,L"VORA RELAY LAB: UNEXPECTED STATUS OR BODY ",response_data.code);
 else pass=1;
out:
 if(h){
  if(event){
   h->cancel(h,0);
   h->configure(h,0);
   ((close_event)b->fn[BS_CLOSE_EVENT])(event);
  }else h->configure(h,0);
 }
 sb->destroy(sb,child);
 if(response_msg.headers){
  ((free_pool)b->fn[BS_FREE_POOL])(response_msg.headers);
  response_msg.headers=0;
 }
 return pass;
}
static void connect_lab_nics(struct system_table*s){
 struct boot_services*b=s->boot;size_t count=0;handle*handles=0;
 status st=((locate_handles)b->fn[BS_LOCATE_HANDLES])(2,&pci_io,0,&count,&handles);
 if(EFI_ERROR(st)||!handles)return;
 for(size_t i=0;i<count&&i<128;i++){
  void**iface=0;
  st=((on_handle)b->fn[BS_HANDLE_PROTOCOL])(handles[i],&pci_io,(void**)&iface);
  if(EFI_ERROR(st)||!iface||!iface[6])continue;
  uint8_t kind=0;
  st=((pci_read)iface[6])(iface,0,11,1,&kind);
  if(!EFI_ERROR(st)&&kind==2){
   st=((connect_controller)b->fn[BS_CONNECT])(handles[i],0,0,1);
   if(EFI_ERROR(st))fault(s,L"VORA RELAY LAB: NIC CONNECT ",st);
  }
 }
 ((free_pool)b->fn[BS_FREE_POOL])(handles);
}
static int qemu_tcg(void){
 uint32_t eax,ebx,ecx,edx;
 __asm__ volatile("cpuid":"=a"(eax),"=b"(ebx),"=c"(ecx),"=d"(edx):"a"(1),"c"(0));
 if(!(ecx&(1u<<31)))return 0;
 __asm__ volatile("cpuid":"=a"(eax),"=b"(ebx),"=c"(ecx),"=d"(edx):"a"(0x40000000u),"c"(0));
 return eax>=0x40000000u&&ebx==0x54474354u&&ecx==0x43544743u&&edx==0x47435447u;
}
void uefi_relay_lab(struct system_table*s,const struct boot_info*b){
 if(!qemu_tcg()){
  say(s,L"VORA RELAY LAB: NOT A TCG TEST GUEST; NETWORK SKIPPED\r\n");
  return;
 }
 static const char ack[]="BOOT-REPORT-RECEIVED\n", offer[]="LAB-CANDIDATE-6-NOT-INSTALLABLE\n";
 say(s,L"VORA RELAY LAB: VIRTUAL NETWORK ONLY. NO DISK WRITES.\r\n");
 connect_lab_nics(s);
 if(!exchange(s,HTTP_POST,L"http://10.0.2.100:18080/v1/report",render(b),ack,sizeof(ack)-1))return;
 say(s,L"VORA RELAY LAB: DEVICE REPORT ACKNOWLEDGED\r\n");
 if(!exchange(s,HTTP_GET,L"http://10.0.2.100:18080/v1/latest",0,offer,sizeof(offer)-1))return;
 say(s,L"VORA RELAY LAB: UPDATE METADATA READ; NOTHING INSTALLED\r\n");
 if(!usb_trial_lab_confirm(s)){
  say(s,L"VORA RELAY LAB: NO APPROVAL; DOWNLOAD SKIPPED\r\n");
  return;
 }
 if(!exchange(s,HTTP_GET,L"http://10.0.2.100:18080/v1/test-file",0,0,22))return;
 static const unsigned char expected[32]={ 0xb5,0x69,0xb1,0xe9,0xea,0x91,0xf6,0x4b,0x40,0xe9,0x65,0xb6,0xdb,0xa8,0xa8,0x3a,0x22,0x04,0xe8,0x39,0x17,0x6e,0x6b,0x6a,0x37,0x8f,0xaf,0x10,0x3b,0xda,0xa5,0x4d };
 unsigned char digest[32];
 update_sha256((const unsigned char*)incoming,response_msg.size,digest);
 if(!exact((const char*)digest,sizeof digest,(const char*)expected,sizeof expected)){
  say(s,L"VORA RELAY LAB: DOWNLOAD DIGEST REJECTED\r\n");
  return;
 }
 say(s,L"VORA RELAY LAB: TEST DOWNLOAD VERIFIED IN MEMORY; NOTHING INSTALLED\r\n");
}
