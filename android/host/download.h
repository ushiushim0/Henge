/* Android: a resuming download over the curl stand-in (see download.c). */
#ifndef HENGE_ANDROID_DOWNLOAD_H
#define HENGE_ANDROID_DOWNLOAD_H
/* url to path, continuing whatever path already holds. 0 when it is all there, or -1. */
int hv_download(const char *url, const char *path);
#endif
