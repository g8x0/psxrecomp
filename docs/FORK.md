# What this fork changes

`master` follows [upstream](https://github.com/RetroPortingToolKit/psxrecomp)
plus fixes on their way there as small pull requests. Two things stay different:

- **No recomp-ui.** `PSX_RECOMP_UI` defaults to `OFF` and `title.launcher` to
  `"external"`. Adding, building and packaging a title never fetch or ship
  recomp-ui. A title brings its own launcher.
- **recomp-image-core is held at `43ffef557`** until its Windows (libc++) build
  is fixed.

Cut pull request branches from upstream's `master`, not from this one.
