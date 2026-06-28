{
  "targets": [
    {
      "target_name": "qmc2",
      "sources": [
        "src/addon.cpp",
        "src/tea.cpp",
        "src/ekey.cpp",
        "src/rc4.cpp",
        "src/qmc2.cpp"
      ],
      "include_dirs": [
        "<!@(node -p \"require('node-addon-api').include\")",
        "src"
      ],
      "defines": [
        "NAPI_VERSION=9",
        "NAPI_DISABLE_CPP_EXCEPTIONS"
      ],
      "cflags!": ["-fno-exceptions"],
      "cflags_cc!": ["-fno-exceptions"],
      "conditions": [
        ["OS=='win'", {
          "msvs_settings": {
            "VCCLCompilerTool": {
              "ExceptionHandling": 0,
              "LanguageStandard": "stdcpp17",
              "AdditionalOptions": ["/utf-8"]
            }
          }
        }],
        ["OS=='mac'", {
          "xcode_settings": {
            "GCC_ENABLE_CPP_EXCEPTIONS": "NO",
            "CLANG_CXX_LANGUAGE_STANDARD": "c++17"
          }
        }],
        ["OS=='linux'", {
          "cflags_cc": ["-std=c++17"]
        }]
      ]
    }
  ]
}
