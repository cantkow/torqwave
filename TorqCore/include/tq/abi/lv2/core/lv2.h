#ifndef TQ_LV2_CORE_H
#define TQ_LV2_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
 #define LV2_SYMBOL_EXPORT __declspec(dllexport)
#else
 #define LV2_SYMBOL_EXPORT __attribute__((visibility("default")))
#endif

typedef void* LV2_Handle;

typedef struct LV2_Feature
{
    const char* URI;
    void* data;
} LV2_Feature;

typedef struct LV2_Descriptor
{
    const char* URI;
    LV2_Handle (*instantiate) (const struct LV2_Descriptor* descriptor,
                               double sample_rate,
                               const char* bundle_path,
                               const LV2_Feature* const* features);
    void (*connect_port) (LV2_Handle instance, uint32_t port, void* data_location);
    void (*activate) (LV2_Handle instance);
    void (*run) (LV2_Handle instance, uint32_t sample_count);
    void (*deactivate) (LV2_Handle instance);
    void (*cleanup) (LV2_Handle instance);
    const void* (*extension_data) (const char* uri);
} LV2_Descriptor;

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor (uint32_t index);

#ifdef __cplusplus
}
#endif

#endif /* TQ_LV2_CORE_H */
