# BakaMusic Native Modules

`native/` 是被主仓库忽略的私有源码 checkout，仅在重建原生模块时需要。目录下每个带 `binding.gyp` 的一级子目录都会被 `scripts/build-native.js` 发现；当前发布要求：

```text
native/
├── qmc2/
└── ence/
```

构建：

```bash
npm run build:native
```

脚本使用项目固定的 `node-gyp` 编译模块，将 `build/Release/*.node` 复制到 `res/.service/native/`，随后执行导出与平台/架构 smoke。检查已跟踪运行时模块可单独运行：

```bash
npm run smoke:native
```

`native/*/build/` 是本地生成物，不进入主仓库。CI 会把固定 revision 的 native 源码 checkout 到此目录后再构建。
