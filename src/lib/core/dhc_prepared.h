/* SPDX-License-Identifier: MIT */
#ifndef DHC_PREPARED_H
#define DHC_PREPARED_H

#include "dhc_block_model.h"
#include "dhc_block_format.h"
#include "dhc_subchannel.h"

/* 两种表仅指向自身存储中的数组。span 从对齐后的表头算起。 */
typedef struct {
    DhcSymbolTransform symbolTT_fse[256];
    uint16_t *stateTable_fse;
} DhcEncCtx;

struct DhcCTable {
    size_t span;
    int B;
    int all_present;
    uint8_t present[256];
    int freq_size;
    uint8_t freq[DHC_ENC_FREQ_MAX_BYTES];
    DhcEncCtx enc;
};

struct DhcDTable {
    size_t span;
    int B;
    uint16_t levels[256];
    const struct DhcDecCell *cells;
    const uint64_t *original;
};

/* 建表共用同一段临时区。构树成功后，子信道后的空间可以立即复用。 */
int dhc_prepare_encoder(DhcCtx *ctx, DhcWorkspace scratch,
                        const uint16_t levels[256], DhcEncCtx *enc);
size_t dhc_decoder_storage(int B);
int dhc_prepare_decoder(DhcDTable *dt, const DhcCtx *ctx, DhcWorkspace cells,
                        DhcWorkspace aux);
int dhc_decode_prepared(const DhcDTable *dt, const DhcAnsBlkHeader *h, uint8_t *dst);

#endif
