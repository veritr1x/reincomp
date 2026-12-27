/* Unity 2019.4.29f1 in the two 3.7.1 ARM64 players. The regions have
 * different text layouts. Use only with the site-specific CRC/branch checks. */
#ifndef RD_UNITY_BUILD_H
#define RD_UNITY_BUILD_H
#ifdef NIER_JP
#define RD_UNITY_VALUE(global,jp) (jp)
#else
#define RD_UNITY_VALUE(global,jp) (global)
#endif
#define RD_UNITY_TEXT_SIZE RD_UNITY_VALUE(0x11e7c94, 0x11e7904)
#endif
