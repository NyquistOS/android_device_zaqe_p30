/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The file descriptors of a buffer handle from MediaTek's PowerVR gralloc.
 *
 * drm_hwcomposer reads a buffer's layout from the mapper's standard metadata,
 * but which of the handle's file descriptors hold the planes depends on the
 * gralloc, so it leaves BufferInfoMapperMetadata::GetFds to the platform.
 * MediaTek's PowerVR gralloc lays the descriptors out as:
 *
 *   data[0]               the buffer's gralloc_extra regions (a GED GE file,
 *                         not a dma-buf)
 *   data[1 .. numFds - 2] one dma-buf per allocation, holding the planes at
 *                         the offsets the plane layouts give
 *   data[numFds - 1]      the gralloc's private metadata (a dma-buf)
 */

#include <cutils/native_handle.h>
#include <utils/Errors.h>

#include "bufferinfo/BufferInfo.h"
#include "bufferinfo/BufferInfoMapperMetadata.h"
#include "utils/log.h"

namespace android::drm_hwcomposer {

namespace {
constexpr int kGeFds = 1;
constexpr int kMetadataFds = 1;
}  // namespace

int BufferInfoMapperMetadata::GetFds(buffer_handle_t handle, BufferInfo *bo) {
  const int first = kGeFds;
  const int last = handle->numFds - kMetadataFds - 1;

  if (last < first) {
    ALOGE("Handle has %d fds; expected gralloc_extra, the buffer and its "
          "metadata",
          handle->numFds);
    return BAD_VALUE;
  }

  int fd_index = first;
  for (int i = 0; i < kBufferMaxPlanes; i++) {
    /* The planes end at the first without a size */
    if (bo->sizes[i] <= 0) {
      if (i == 0) {
        ALOGE("Bad handle metadata");
        return BAD_VALUE;
      }
      break;
    }

    /* A plane at offset zero, past the first, is in the next allocation */
    if (i != 0 && bo->offsets[i] == 0) {
      if (++fd_index > last) {
        ALOGE("Handle has no fd for plane %d", i);
        return BAD_VALUE;
      }
    }

    bo->prime_fds[i] = handle->data[fd_index];
    if (bo->prime_fds[i] <= 0) {
      ALOGE("Invalid prime fd for plane %d", i);
      return BAD_VALUE;
    }
  }

  return 0;
}

}  // namespace android::drm_hwcomposer
