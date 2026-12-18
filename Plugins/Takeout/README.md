# Takeout

An Unreal Engine editor plugin that works alongside [Suzie](https://github.com/trumank/Suzie) so a shipped game's cooked assets can load in a cooked editor.

Suzie recreates a game's native classes and structs from a jmap. Takeout matches their serialized property layouts, native gameplay tags, and IoStore imports to the shipped game so its cooked assets can load in the editor.

## Install

Copy this repository into `Plugins/Takeout` in your Unreal project and enable `Takeout` in your `.uproject` file.

## Custom struct serializers

If a game has natively serialized structs (`STRUCT_SerializeNative`), register their binary serializers from your project's editor module (in a `PreDefault` or `Default` loading phase, before `Suzie` runs in `PostEngineInit`):

```cpp
#include "TakeoutCustomSerializers.h"

TakeoutCustomSerializers::RegisterStructSerializer(
    TEXT("/Script/MyGame.MyNativeStruct"),
    &MySerializeFn);
```

## License

MIT. Based on cooked-editor work by Buckminsterfullerene02 for Suzie. See [LICENSE](LICENSE).
