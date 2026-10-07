# BakaMusic Native Modules (`baka-native`)

私有仓库：为 [BakaMusic](https://github.com/Zencok/BakaMusic) 提供 **N-API 预构建** 模块。

| 模块 | 作用 |
|------|------|
| `qmc2` | QQ 音乐 QMC2 流解密 |
| `ence` | CENC / AES-CTR M4A 流解密 |
| `taglib` | **TagLib（默认 latest）** 统一读写音轨标签 / 歌词 / 封面 |
| `transcode` | MP4/M4A codec 快速探测与异步 libmpv 转码 |
| `smtc` | Windows System Media Transport Controls；macOS MediaPlayer Now Playing；Linux stub（应用侧使用 JavaScript MPRIS2） |

## 分发模型（对齐 mpv-libre-runtime）

1. 本仓库 CI 按平台矩阵编译（**Electron 44.6.0 headers**）
2. 产出 `baka-native-<platform-arch>.{7z,tar.xz,zip}` + `fragment-*.json`
3. tag `native-*` 时组装 `native-manifest-v1.json` 并发布 GitHub Release
4. **主仓只下载并校验产物**，不再在应用 CI 里编 C++/TagLib

主仓清单：`BakaMusic/scripts/native-modules-manifest.json`  
主仓安装：`npm run native:install`

## 本地构建

```bash
npm ci
npm run build              # -> dist/<platform-arch>/*.node
node scripts/smoke.cjs --electron
npm run package:platform   # -> release-assets/
```

依赖：

- Node `24.19.0`+
- Python 3.x + 平台 C++ 工具链
- `taglib` 另需 **CMake**（`prepare.cjs` 默认查询 GitHub **releases/latest**，下载并静态编译）

可选环境变量：

| 变量 | 含义 |
|------|------|
| `ELECTRON_VERSION` | 默认 `44.6.0` |
| `CMAKE` | cmake 可执行文件路径 |
| `TAGLIB_VERSION` | 默认 `latest`；可钉死具体版本号 |
| `TAGLIB_SOURCE_URL` | 覆盖 TagLib 源码包 URL |
| `TAGLIB_SHA256` | 可选校验 |

## 发布

```bash
git tag native-electron-44.6.0-<shortsha>
git push origin native-electron-44.6.0-<shortsha>
```

Actions 会构建五平台、上传 Release，并附带 `native-manifest-v1.json`。  
主仓随后运行 `npm run native:update-manifest`（或手改清单）锁定该 release。

## 模块布局

```text
qmc2/          binding.gyp + src
ence/          binding.gyp + src
taglib/        binding.gyp + src + prepare.cjs
transcode/     binding.gyp + src（运行时动态加载随包 libmpv）
smtc/          binding.gyp + src（Windows WinRT SMTC、macOS MediaPlayer，Linux stub）
scripts/       build-all / package-platform / assemble-manifest / smoke
.github/workflows/build-release.yml
```

`build/`、`deps/`、`third_party/`、`dist/`、`release-assets/` 均为本地/CI 生成物，不进 git。
