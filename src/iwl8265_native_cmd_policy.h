#ifndef VORAMNIA_IWL8265_NATIVE_CMD_POLICY_H
#define VORAMNIA_IWL8265_NATIVE_CMD_POLICY_H
#include "iwl8265_native_dma.h"

/* 8265's first data and shared SRAM apertures. The gap is never memory. */
enum { IWL_DEVICE_SMEM=0x400000u, IWL_DEVICE_SMEM_END=0x468000u,
       IWL_DEVICE_DCCM=0x800000u, IWL_DEVICE_DCCM_END=0x818000u };
static inline int iwl_native_cmd_inside(uint32_t start,uint32_t n,uint32_t lo,uint32_t hi){
 return start>=lo&&start<hi&&n&&n<=hi-start;
}
static inline int iwl_native_cmd_sram(uint32_t start,uint32_t n){
 return !(start&3u)&&(iwl_native_cmd_inside(start,n,IWL_DEVICE_SMEM,IWL_DEVICE_SMEM_END)||
                      iwl_native_cmd_inside(start,n,IWL_DEVICE_DCCM,IWL_DEVICE_DCCM_END));
}
static inline int iwl_native_cmd_scheduler(uint32_t start){
 return iwl_native_cmd_sram(start,IWL_CMD_SCD_END);
}
/* Coarse BAR whitelist. The scoped command bus separately constrains
 * every indirect selector, SRAM word, and register value by purpose. */
static inline int iwl_native_cmd_read_reg(uint32_t reg){
 return reg==0x41c||reg==0x450||reg==0x19d0||reg==0x19e0||reg==0x19e4||
        reg==0x1bc8||reg==0x1eb0||(reg>=0x1d00&&reg<=0x1de0&&!(reg&31u));
}
static inline int iwl_native_cmd_write_reg(uint64_t base,uint32_t reg,uint32_t value){
 switch(reg){
 case 0x40c:case 0x410:return iwl_native_cmd_sram(value,4);
 case 0x418:return value==0||value==0x00400040u;
 case 0x444:case 0x448:return (value&0xfff00000u)==0x03000000u;
 case 0x44c:return 1;
 case 0x460:return value<=IWL_CMD_LIMIT||
  (((value>>8)==4u||(value>>8)==5u)&&(value&0xffu)<256u);
 case 0x19d0:return base&&value==(base+IWL_NATIVE_COMMAND_TX)>>8;
 case 0x19e0:case 0x19e4:return value&&value<=0x0fffffffu&&!(value&15u);
 case 0x1bc8:return value&&value<=IWL_INIT_RX_PAGES&&!(value%IWL_RX_POST);
 case 0x1d20:case 0x1d60:case 0x1de0:return !value||value==0x80000008u;
 default:return 0;
 }
}
#endif
