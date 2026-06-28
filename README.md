# BakaMusic Native Modules

Private native source repository for BakaMusic release builds.

The public BakaMusic workflow checks out this repository into `native/` before
running `npm run build:native`. The repository root must therefore contain native
module directories directly:

- `qmc2/`
- `ence/`

Build output stays in each module's `build/` directory and is ignored here.
