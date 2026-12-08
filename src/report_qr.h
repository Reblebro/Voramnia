#ifndef VORAMNIA_REPORT_QR_H
#define VORAMNIA_REPORT_QR_H
#include <stdint.h>
#include <stddef.h>
/* Fixed QR Model 2 Version 4-L, Byte mode, mask 0, no heap or host runtime. */
enum { REPORT_QR_SIDE=33, REPORT_QR_CAPACITY=78 };
struct report_qr { uint8_t cells[REPORT_QR_SIDE][REPORT_QR_SIDE]; };
int report_qr_encode(struct report_qr*,const char*,size_t);
#endif
