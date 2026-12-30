# Portable Linux packages support multiple FFmpeg library layouts. These
# pinned x86-64 SDKs are only headers, never linked or packed with the mod.
function(screen_headers_for major version digest)
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/${major}")
    set(package "${directory}/ffmpeg-${version}.pkg.tar.zst")
    file(MAKE_DIRECTORY "${directory}")
    file(DOWNLOAD "https://archive.archlinux.org/packages/f/ffmpeg/ffmpeg-2%3A${version}-x86_64.pkg.tar.zst"
        "${package}" EXPECTED_HASH "SHA256=${digest}" TLS_VERIFY ON TIMEOUT 120)
    file(ARCHIVE_EXTRACT INPUT "${package}" DESTINATION "${directory}"
        PATTERNS "usr/include/libavcodec/*" "usr/include/libavutil/*" "usr/include/libswscale/*")
    list(APPEND screen_headers "${directory}/usr/include")
    set(screen_headers "${screen_headers}" PARENT_SCOPE)
endfunction()

screen_headers_for(60 6.1.1-7 e4c9468bf15c08a4ef2875be99c99261f0769559d92cde7d25acacac5515e9fd)
screen_headers_for(61 7.1.1-5 1f58e2c84699f6d2972023a254acdfeef6d414a3a69701db7a65fbdab3f2364a)
screen_headers_for(62 8.1.2-9 88520e395c2129996cfffe33f20aa72dda9d4e6b09d93e9dd3b1f4b82368e7d2)
screen_headers_for(63 9.1-4 17f4149378a59e5d07e1e2f7e52e14c34f42d3769fbd88bbd45be42c0d571b6b)
