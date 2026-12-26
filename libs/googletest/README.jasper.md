# googletest in JasperEngine

- Upstream: https://github.com/google/googletest, tag `v1.17.0` (BSD-3-Clause, `LICENSE`).
  Release tarball sha256 `65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c`.
- Used by: the unit-test targets only (`jasperengine-core-tests`, `jasperengine-editor-tests`,
  `jasperengine-htmlui-tests`, `jasperengine-htmlui-editor-tests`; see `docs/testing.md`). Tests
  only: it is never linked into the editor, the engine or an exported game, and is not installed.
- Added to a build by `engine/cmake/JasperTesting.cmake` (`EXCLUDE_FROM_ALL`, warnings off), with
  googlemock enabled.

## Vendored (byte for byte from the tag, but for the patch below)
`CMakeLists.txt`, `LICENSE`, `README.md`, `CONTRIBUTORS`, and for `googletest/` and `googlemock/`
each: `CMakeLists.txt`, `README.md`, `cmake/`, `include/`, `src/`.

Not vendored: `docs/`, `ci/`, `.github/`, the Bazel files, `googletest/samples/` and both
`test/` directories (googletest's own tests; `gtest_build_tests`/`gmock_build_tests` stay OFF).

## Ours
One patch, marked `JasperEngine` in the source. Updating: replace the directories listed above from the
new tag, apply it again, update the version here and in `NOTICE.md`.

- `googletest/include/gtest/internal/gtest-port.h`: `GTEST_AMBIGUOUS_ELSE_BLOCKER_` is empty on
  MSVC, as upstream has it for the Intel compiler. It is `switch (0) case 0: default:` in every
  `EXPECT_` and `ASSERT_`, and MSVC (19.40 to 19.51 at least, also with `/Od`) skips the statement
  after such a switch when it evaluates a lambda as a constant. It does that for a `const` local of
  a scalar type: after `const float x = lambda();`, each use of `x` by value (`EXPECT_NEAR`, `x +
  1`; not a reference, as `EXPECT_EQ` takes) was the value the lambda's variable had before its
  `EXPECT_`. The macro only silences a GCC and Clang warning.
  `GtestMacros.AConstTakesWhatALambdaWithAnExpectReturns` fails on Windows without the patch. (No
  line is added, so the other platforms' ccache entries stay valid.)
