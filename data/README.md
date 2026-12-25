# Asset provenance and licences

The runtime workload consists of **12 original files, 19,582,771 bytes**, from two models in [Khronos glTF Sample Assets](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea). The source commit is `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`; files were retrieved on November 29, 2026 UTC.

| Model | Original files | Attribution | Licence evidence |
| --- | --- | --- | --- |
| BoomBox | glTF JSON, binary geometry buffer, four PNG textures | Microsoft, 2017 | [Pinned model metadata](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/BoomBox/README.md), [local copy](provenance/BoomBox.README.txt) |
| WaterBottle | glTF JSON, binary geometry buffer, four PNG textures | Microsoft, 2017 | [Pinned model metadata](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/WaterBottle/README.md), [local copy](provenance/WaterBottle.README.txt) |

Both models' metadata identifies **CC0**, linked to the [Creative Commons CC0 1.0 legal code](https://creativecommons.org/publicdomain/zero/1.0/legalcode). This is a per-model selection, not an assumption that every file in the Khronos collection has the same licence. No other models are included.

`asset-manifest.json` records the exact pinned raw URL, byte length, SHA-256, model and origin for every source asset. Original bytes are preserved, including glTF JSON line endings. The browser displays original texture images; it does not render a scene. The screenshot/recording depicts this project's inspector rather than an upstream renderer.

The C++ library reads each file through the local filesystem. `.gltf` files receive priority zero, `.bin` files priority five and textures priority ten in the experiment. These are application policy choices for this demonstration, not behavior specified by the assets or a measured game workload.

## Generated fixtures

`src/main.cpp` generates deterministic files for memory pressure, cancellation, generation fencing, corruption, truncation, shutdown and bounded-trace experiments. `tests/runtime_tests.cpp` creates separate temporary fixtures for its test cases. These files are labeled `generated-fault-fixture` or `generated-test-fixture`, stored outside `data/assets`, and never represented as public source data.

## Vendored code

| Dependency | Pinned revision | Licence |
| --- | --- | --- |
| [nlohmann/json](https://github.com/nlohmann/json/tree/55f93686c01528224f448c19128836e7df245f72) | `55f93686c01528224f448c19128836e7df245f72` (v3.12.0) | [MIT](../third_party/nlohmann/LICENSE.MIT) |
| [PicoSHA2](https://github.com/okdshin/PicoSHA2/tree/161cb3fc4170fa7a3eca9e582cebd27cc4d1fe29) | `161cb3fc4170fa7a3eca9e582cebd27cc4d1fe29` | [MIT](../third_party/picosha2/LICENSE) |

`third_party/manifest.json` records original download URLs and hashes for the headers and licence files. The independent verifier checks these bytes as well as the original assets. No third-party JavaScript, web fonts, analytics or CDN assets are required by the inspector.

## Scenery for the show

`stage/show.json` lists twelve more CC0 models from [Khronos glTF Sample Assets](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/6927e3f720516e33929f0361d564a2c075f4b3d2), each with the real size of its `.glb` file. The pictures in `stage/props/` were drawn from those files with Three.js.

| Piece | Model | By |
| --- | --- | --- |
| Avocado, fish, boombox, corset, bottle | Avocado, BarramundiFish, BoomBox, Corset, WaterBottle | Microsoft |
| Lantern | Lantern | sbtron |
| Teacup | DiffuseTransmissionTeacup | Poly Haven, Eric Chadwick |
| Flowers, chair | GlassVaseFlowers, SheenChair | Eric Chadwick |
| Car | ToyCar | Guido Odendahl |
| Monkey | IridescenceSuzanne | Mathias Kanzler |
| Skull | ScatteringSkull | Vladimir Petkovic |

The street, the walk and the two fonts' licences are in `stage/`.
