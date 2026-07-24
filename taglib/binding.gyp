{
  "targets": [
    {
      "target_name": "taglib",
      "sources": [
        "src/addon.cpp"
      ],
      "include_dirs": [
        "<!@(node -p \"require('node-addon-api').include\")",
        "deps/include",
        "deps/include/taglib"
      ],
      "defines": [
        "NAPI_VERSION=9",
        "TAGLIB_STATIC"
      ],
      "cflags!": ["-fno-exceptions", "-fno-rtti"],
      "cflags_cc!": ["-fno-exceptions", "-fno-rtti"],
      "cflags_cc": [
        "-std=c++17",
        "-fexceptions",
        "-frtti"
      ],
      "conditions": [
        ["OS=='win'", {
          "libraries": [
            "<(module_root_dir)/deps/lib/tag.lib"
          ],
          "msvs_settings": {
            "VCCLCompilerTool": {
              "ExceptionHandling": 1,
              "RuntimeTypeInfo": "true",
              "RuntimeLibrary": 0,
              "AdditionalOptions": [
                "/utf-8",
                "/EHsc",
                "/GR",
                "/MT",
                "/std:c++17"
              ]
            }
          }
        }],
        ["OS=='mac'", {
          "libraries": [
            "<(module_root_dir)/deps/lib/libtag.a"
          ],
          "xcode_settings": {
            "GCC_ENABLE_CPP_EXCEPTIONS": "YES",
            "GCC_ENABLE_CPP_RTTI": "YES",
            "CLANG_CXX_LANGUAGE_STANDARD": "c++17",
            "MACOSX_DEPLOYMENT_TARGET": "11.0",
            "OTHER_CPLUSPLUSFLAGS": [
              "-fexceptions",
              "-frtti",
              "-std=c++17"
            ]
          }
        }],
        ["OS=='linux'", {
          "libraries": [
            "<(module_root_dir)/deps/lib/libtag.a"
          ],
          "cflags_cc": [
            "-std=c++17",
            "-fexceptions",
            "-frtti"
          ],
          "ldflags": [
            "-Wl,--exclude-libs,ALL"
          ]
        }]
      ]
    }
  ]
}
