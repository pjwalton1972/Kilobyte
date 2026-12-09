/*
 *  In-memory DMS unpacking for Kilobyte, after xDMS's pfile.c
 *  (xDMS v1.3 by Andre Rodrigues de la Rocha, public domain).
 */
#include <stdlib.h>
#include <string.h>
#include "cdata.h"
#include "u_init.h"
#include "u_rle.h"
#include "u_quick.h"
#include "u_medium.h"
#include "u_deep.h"
#include "u_heavy.h"
#include "crc_csum.h"
#include "dms_mem.h"

#define HEADLEN 56
#define THLEN 20
#define TRACK_BUFFER_LEN 32000
#define TEMP_BUFFER_LEN 32000

UCHAR *text;

static USHORT unpack_track(UCHAR *b1, UCHAR *b2, USHORT pklen2, USHORT unpklen, UCHAR cmode, UCHAR flags) {
	switch (cmode) {
		case 0: memcpy(b2, b1, unpklen); break;
		case 1: if (Unpack_RLE(b1, b2, unpklen)) return 1; break;
		case 2: if (Unpack_QUICK(b1, b2, pklen2) || Unpack_RLE(b2, b1, unpklen)) return 1; memcpy(b2, b1, unpklen); break;
		case 3: if (Unpack_MEDIUM(b1, b2, pklen2) || Unpack_RLE(b2, b1, unpklen)) return 1; memcpy(b2, b1, unpklen); break;
		case 4: if (Unpack_DEEP(b1, b2, pklen2) || Unpack_RLE(b2, b1, unpklen)) return 1; memcpy(b2, b1, unpklen); break;
		case 5: case 6:
			if (Unpack_HEAVY(b1, b2, cmode == 5 ? (flags & 7) : (flags | 8), pklen2)) return 1;
			if (flags & 4) { if (Unpack_RLE(b2, b1, unpklen)) return 1; memcpy(b2, b1, unpklen); }
			break;
		default: return 1;
	}
	if (!(flags & 1)) Init_Decrunchers();
	return 0;
}

int dms_unpack(const uint8_t *in, size_t len, uint8_t *out, size_t outmax, size_t *outlen) {
	UCHAR *b1, *b2;
	size_t p = HEADLEN, top = 0;
	int ret = DMS_OK, tracks = 0;
	*outlen = 0;
	if (len < HEADLEN || memcmp(in, "DMS!", 4) != 0) return DMS_NOTDMS;
	if ((USHORT)((in[HEADLEN - 2] << 8) | in[HEADLEN - 1]) != CreateCRC((UCHAR *)in + 4, HEADLEN - 6)) return DMS_BADDATA;
	if (in[11] & 2) return DMS_ENCRYPTED;
	if (((in[50] << 8) | in[51]) == 7) return DMS_BADDATA;
	b1 = (UCHAR *)calloc(TRACK_BUFFER_LEN, 1);
	b2 = (UCHAR *)calloc(TRACK_BUFFER_LEN, 1);
	text = (UCHAR *)calloc(TEMP_BUFFER_LEN, 1);
	if (!b1 || !b2 || !text) { free(b1); free(b2); free(text); return DMS_BADDATA; }
	Init_Decrunchers();
	while (p + THLEN <= len) {
		const UCHAR *h = in + p;
		USHORT number, pklen1, pklen2, unpklen, usum, dcrc;
		UCHAR flags, cmode;
		if (h[0] != 'T' || h[1] != 'R') break;           /* the end of the valid data */
		if (CreateCRC((UCHAR *)h, THLEN - 2) != (USHORT)((h[THLEN - 2] << 8) | h[THLEN - 1])) { ret = DMS_BADDATA; break; }
		number = (USHORT)((h[2] << 8) | h[3]);
		pklen1 = (USHORT)((h[6] << 8) | h[7]);
		pklen2 = (USHORT)((h[8] << 8) | h[9]);
		unpklen = (USHORT)((h[10] << 8) | h[11]);
		flags = h[12]; cmode = h[13];
		usum = (USHORT)((h[14] << 8) | h[15]);
		dcrc = (USHORT)((h[16] << 8) | h[17]);
		p += THLEN;
		if (pklen1 > TRACK_BUFFER_LEN || pklen2 > TRACK_BUFFER_LEN || unpklen > TRACK_BUFFER_LEN || p + pklen1 > len) { ret = DMS_BADDATA; break; }
		memcpy(b1, in + p, pklen1);
		p += pklen1;
		if (CreateCRC(b1, pklen1) != dcrc) { ret = DMS_BADDATA; break; }
		/* Track 80 is FILE_ID.DIZ, 0xFFFF a banner, and track 0 of 1024 bytes a fake boot block. */
		if (number < 80 && unpklen > 2048) {
			size_t at = (size_t)number * unpklen;
			memset(b2, 0, unpklen);
			if (unpack_track(b1, b2, pklen2, unpklen, cmode, flags) || usum != Calc_CheckSum(b2, unpklen)) { ret = DMS_BADDATA; break; }
			if (at + unpklen <= outmax) {
				memcpy(out + at, b2, unpklen);
				if (at + unpklen > top) top = at + unpklen;
				tracks++;
			}
		}
	}
	free(b1); free(b2); free(text); text = NULL;
	*outlen = top;
	if (ret == DMS_OK && tracks == 0) ret = DMS_BADDATA;
	return ret;
}
