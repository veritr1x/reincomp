/* sys/system_properties.h for Bunker's native code in the Switch loader: no properties. */
#ifndef BUNKER_COMPAT_SYSPROP_H
#define BUNKER_COMPAT_SYSPROP_H
#define PROP_VALUE_MAX 92
static inline int __system_property_get(const char *name, char *value) { (void)name; value[0] = 0; return 0; }
#endif
