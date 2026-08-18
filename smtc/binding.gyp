{
  "targets": [
    {
      "target_name": "smtc",
      "sources": [],
      "include_dirs": [
        "<!@(node -p \"require('node-addon-api').include\")"
      ],
      "defines": [
        "NAPI_VERSION=9",
        "NAPI_DISABLE_CPP_EXCEPTIONS"
      ],
      "cflags!": ["-fno-exceptions"],
      "cflags_cc!": ["-fno-exceptions"],
      "conditions": [
        ["OS=='win'", {
          "sources": [
            "src/addon.cpp"
          ],
          "libraries": [
            "runtimeobject.lib"
          ],
          "msvs_settings": {
            "VCCLCompilerTool": {
              "ExceptionHandling": 1,
              "AdditionalOptions": ["/std:c++20", "/utf-8"]
            }
          }
        }],
        ["OS=='mac'", {
          "sources": [
            "src/addon.mm"
          ],
          "link_settings": {
            "libraries": [
              "-framework AppKit",
              "-framework Foundation",
              "-framework MediaPlayer"
            ]
          },
          "xcode_settings": {
            "CLANG_ENABLE_OBJC_ARC": "YES",
            "GCC_ENABLE_CPP_EXCEPTIONS": "YES",
            "CLANG_CXX_LANGUAGE_STANDARD": "c++20",
            "MACOSX_DEPLOYMENT_TARGET": "12.0",
            "OTHER_CPLUSPLUSFLAGS": ["-fblocks"]
          }
        }],
        ["OS=='linux'", {
          "sources": [
            "src/addon.cpp"
          ],
          "cflags_cc": ["-std=c++20", "-fexceptions"]
        }]
      ]
    }
  ]
}
