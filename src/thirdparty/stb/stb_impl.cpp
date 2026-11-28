//=============================================================================//
//
// Purpose: The one compiled copy of the stb single header libraries the SDK
//          uses. Consumers include <stb/stb_image.h> and the like for the
//          declarations only.
//
//=============================================================================//
#include <cstdint>

// Only the formats custom Titan insignias accept; no file API (the SDK reads
// the file itself).
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PSD
#define STBI_NO_STDIO
#define STBI_FAILURE_USERMSG
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb_image_resize2.h"

#define STB_DXT_IMPLEMENTATION
#include "stb_dxt.h"
