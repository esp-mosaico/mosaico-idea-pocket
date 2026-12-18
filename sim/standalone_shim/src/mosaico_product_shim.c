// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: ABI v3 product descriptor and manifest contract helpers. */
#include "mosaico_content_adapter.h"
#include "mosaico_product.h"
#include "mosaico_product_contract.h"

#include <string.h>

static bool non_empty(const char *s)
{
    return s != NULL && s[0] != '\0';
}

static void set_reason(const char **reason, const char *msg)
{
    if (reason != NULL) *reason = msg;
}

bool mosaico_content_adapter_validate(const mosaico_content_adapter_t *adapter,
                                      const char **reason)
{
    set_reason(reason, NULL);
    if (adapter == NULL) {
        set_reason(reason, "adapter is NULL");
        return false;
    }
    if (!non_empty(adapter->id) || !non_empty(adapter->version)) {
        set_reason(reason, "adapter id/version missing");
        return false;
    }
    if (adapter->themes == NULL || adapter->theme_count == 0u ||
        adapter->default_theme >= adapter->theme_count) {
        set_reason(reason, "adapter themes invalid");
        return false;
    }
    if (adapter->modes == NULL || adapter->mode_count == 0u ||
        adapter->mode_count > MOSAICO_SPEC_MAX_MODES) {
        set_reason(reason, "adapter modes invalid");
        return false;
    }
    for (uint8_t i = 0u; i < adapter->mode_count; ++i) {
        if (!non_empty(adapter->modes[i].zh) || !non_empty(adapter->modes[i].en) ||
            adapter->modes[i].styles == 0u || adapter->modes[i].styles > MOSAICO_SPEC_MAX_STYLES) {
            set_reason(reason, "adapter mode entry invalid");
            return false;
        }
    }
    if (adapter->guide_line_count > MOSAICO_SPEC_MAX_GUIDE_LINES) {
        set_reason(reason, "too many guide lines");
        return false;
    }
    return true;
}

void mosaico_product_descriptor_from_legacy(mosaico_product_descriptor_t *out,
                                            const mosaico_content_adapter_t *adapter)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->abi_version = MOSAICO_PRODUCT_ABI_VERSION;
    out->struct_size = (uint32_t)sizeof(mosaico_product_descriptor_t);
    out->legacy_ui = adapter;
}

bool mosaico_product_validate(const mosaico_product_descriptor_t *product,
                              const char **reason)
{
    set_reason(reason, NULL);
    if (product == NULL) {
        set_reason(reason, "product descriptor is NULL");
        return false;
    }
    if (product->abi_version != MOSAICO_PRODUCT_ABI_VERSION) {
        set_reason(reason, "unsupported product ABI version");
        return false;
    }
    if (product->struct_size < sizeof(mosaico_product_descriptor_t)) {
        set_reason(reason, "product descriptor struct_size too small");
        return false;
    }
    if (!mosaico_content_adapter_validate(product->legacy_ui, reason)) {
        return false;
    }
    if ((product->capabilities & ~MOSAICO_PRODUCT_CAPABILITY_MASK) != 0u) {
        set_reason(reason, "unknown product capability bit");
        return false;
    }
    if (product->policy.frame_interval_ms != 0u &&
        (product->policy.frame_interval_ms < MOSAICO_PRODUCT_FRAME_INTERVAL_MIN_MS ||
         product->policy.frame_interval_ms > MOSAICO_PRODUCT_FRAME_INTERVAL_MAX_MS)) {
        set_reason(reason, "frame_interval_ms out of range");
        return false;
    }
    if (product->capabilities != 0u && product->ops == NULL) {
        set_reason(reason, "capabilities declared without ops");
        return false;
    }
    if ((product->capabilities & MOSAICO_PRODUCT_CAP_EVENTS) != 0u && product->ops->on_event == NULL) {
        set_reason(reason, "EVENTS capability missing on_event");
        return false;
    }
    if ((product->capabilities & MOSAICO_PRODUCT_CAP_TAP) != 0u && product->ops->on_tap == NULL) {
        set_reason(reason, "TAP capability missing on_tap");
        return false;
    }
    if ((product->capabilities & MOSAICO_PRODUCT_CAP_GESTURE) != 0u && product->ops->on_gesture == NULL) {
        set_reason(reason, "GESTURE capability missing on_gesture");
        return false;
    }
    if ((product->capabilities & MOSAICO_PRODUCT_CAP_FRAME) != 0u && product->ops->on_frame == NULL) {
        set_reason(reason, "FRAME capability missing on_frame");
        return false;
    }
    if ((product->capabilities & MOSAICO_PRODUCT_CAP_VOICE) != 0u && product->ops->on_voice == NULL) {
        set_reason(reason, "VOICE capability missing on_voice");
        return false;
    }
    return true;
}

void mosaico_product_event_init(mosaico_product_event_t *event,
                                mosaico_product_event_type_t type,
                                uint32_t timestamp_ms)
{
    if (event == NULL) return;
    memset(event, 0, sizeof(*event));
    event->type = (uint16_t)type;
    event->timestamp_ms = timestamp_ms;
}

bool mosaico_product_event_set_payload(mosaico_product_event_t *event,
                                       const void *payload,
                                       size_t payload_size)
{
    if (event == NULL || payload_size > MOSAICO_PRODUCT_EVENT_PAYLOAD_CAPACITY) return false;
    if (payload_size > 0u && payload == NULL) return false;
    if (payload_size > 0u) memcpy(event->payload, payload, payload_size);
    event->payload_size = (uint16_t)payload_size;
    return true;
}

bool mosaico_product_event_set_text(mosaico_product_event_t *event,
                                    const char *text)
{
    if (event == NULL || text == NULL) return false;
    size_t len = strlen(text);
    if (len + 1u > MOSAICO_PRODUCT_EVENT_PAYLOAD_CAPACITY) return false;
    memcpy(event->payload, text, len + 1u);
    event->payload_size = (uint16_t)(len + 1u);
    return true;
}

bool mosaico_product_contract_validate(const mosaico_product_contract_t *contract,
                                       const mosaico_product_descriptor_t *descriptor,
                                       const char **reason)
{
    set_reason(reason, NULL);
    if (contract == NULL || descriptor == NULL) {
        set_reason(reason, "contract or descriptor is NULL");
        return false;
    }
    if (contract->abi_version != MOSAICO_PRODUCT_CONTRACT_ABI_VERSION ||
        contract->struct_size != sizeof(mosaico_product_contract_t)) {
        set_reason(reason, "contract ABI mismatch");
        return false;
    }
    if (!mosaico_product_validate(descriptor, reason)) {
        return false;
    }
    const mosaico_content_adapter_t *ui = descriptor->legacy_ui;
    if (!non_empty(contract->product_id) || strcmp(contract->product_id, ui->id) != 0) {
        set_reason(reason, "product_id mismatch");
        return false;
    }
    if (!non_empty(contract->product_version) || strcmp(contract->product_version, ui->version) != 0) {
        set_reason(reason, "product_version mismatch");
        return false;
    }
    if (contract->capabilities != descriptor->capabilities) {
        set_reason(reason, "capabilities mismatch");
        return false;
    }
    if (contract->mode_count != ui->mode_count || contract->modes == NULL) {
        set_reason(reason, "mode_count mismatch");
        return false;
    }
    for (uint8_t i = 0u; i < contract->mode_count; ++i) {
        if (contract->modes[i].style_count != ui->modes[i].styles) {
            set_reason(reason, "mode style_count mismatch");
            return false;
        }
    }
    return true;
}

const mosaico_product_contract_copy_t *mosaico_product_contract_copy_find(
    const mosaico_product_contract_t *contract, const char *id)
{
    if (contract == NULL || contract->copy == NULL || id == NULL) return NULL;
    for (uint16_t i = 0u; i < contract->copy_count; ++i) {
        if (contract->copy[i].id != NULL && strcmp(contract->copy[i].id, id) == 0) {
            return &contract->copy[i];
        }
    }
    return NULL;
}

const mosaico_product_contract_region_t *mosaico_product_contract_region_find(
    const mosaico_product_contract_t *contract, const char *id)
{
    if (contract == NULL || contract->regions == NULL || id == NULL) return NULL;
    for (uint16_t i = 0u; i < contract->region_count; ++i) {
        if (contract->regions[i].id != NULL && strcmp(contract->regions[i].id, id) == 0) {
            return &contract->regions[i];
        }
    }
    return NULL;
}

const mosaico_product_contract_style_t *mosaico_product_contract_style_find(
    const mosaico_product_contract_t *contract, uint8_t mode_index, const char *id)
{
    if (contract == NULL || contract->styles == NULL || id == NULL) return NULL;
    for (uint16_t i = 0u; i < contract->style_count; ++i) {
        if (contract->styles[i].mode_index == mode_index &&
            contract->styles[i].id != NULL &&
            strcmp(contract->styles[i].id, id) == 0) {
            return &contract->styles[i];
        }
    }
    return NULL;
}

const mosaico_product_contract_style_t *mosaico_product_contract_style_at(
    const mosaico_product_contract_t *contract, uint8_t mode_index, uint8_t style_index)
{
    if (contract == NULL || contract->styles == NULL) return NULL;
    for (uint16_t i = 0u; i < contract->style_count; ++i) {
        if (contract->styles[i].mode_index == mode_index &&
            contract->styles[i].style_index == style_index) {
            return &contract->styles[i];
        }
    }
    return NULL;
}

const char *mosaico_product_contract_text(const mosaico_product_contract_t *contract,
                                          const char *id, bool lang_en)
{
    const mosaico_product_contract_copy_t *entry =
        mosaico_product_contract_copy_find(contract, id);
    if (entry == NULL) return NULL;
    return lang_en ? entry->en : entry->zh;
}
