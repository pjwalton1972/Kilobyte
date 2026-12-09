/* In-memory DMS unpacking (after xDMS, public domain). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { DMS_OK = 0, DMS_NOTDMS = 1, DMS_BADDATA = 2, DMS_ENCRYPTED = 3 };
/* Unpacks a DMS archive into out (normally 901120 bytes); outlen gets the size used. */
int dms_unpack(const uint8_t *in, size_t len, uint8_t *out, size_t outmax, size_t *outlen);
#ifdef __cplusplus
}
#endif
