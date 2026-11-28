cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "libstb" "" ${FOLDER_CONTEXT} TRUE TRUE )

# stb_image 2.30, stb_image_resize2 2.17 and stb_dxt 1.12 (https://github.com/nothings/stb,
# public domain / MIT, license text at the end of each header), unmodified from the vcpkg
# 'stb' port. The single implementation file below decodes PNG, JPEG, TGA, BMP, GIF and PSD
# from memory (custom Titan insignias, game/shared/titan_insignia_image.cpp).

start_sources()

add_sources( SOURCE_GROUP "Stb"
	"stb_dxt.h"
	"stb_image.h"
	"stb_image_resize2.h"
	"stb_impl.cpp"
)

end_sources()

thirdparty_suppress_warnings()
