/* Android: the engine keeps the host's display layer (a CAMetalLayer on Apple) as a
   retained CFTypeRef. Here it is an opaque pointer the host owns; retain and release do nothing. */
#ifndef HENGE_ANDROID_COREFOUNDATION_H
#define HENGE_ANDROID_COREFOUNDATION_H
typedef const void *CFTypeRef;
static inline CFTypeRef CFRetain(CFTypeRef x) { return x; }
static inline void CFRelease(CFTypeRef x) { (void)x; }
#endif
