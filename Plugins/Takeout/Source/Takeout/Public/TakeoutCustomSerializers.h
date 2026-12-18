#pragma once

#include "CoreMinimal.h"

class UScriptStruct;
class FArchive;

// Registry of custom binary serializers for natively serialized game structs.
namespace TakeoutCustomSerializers
{
	using FStructSerializeFn = bool (*)(FArchive& Ar, void* Data, UScriptStruct* Struct);

	// Must be called before Suzie runs (e.g. in a PreDefault or Default editor module).
	TAKEOUT_API void RegisterStructSerializer(const FString& StructPath, FStructSerializeFn SerializeFn);
	TAKEOUT_API void UnregisterStructSerializer(const FString& StructPath);
	TAKEOUT_API FStructSerializeFn FindStructSerializer(const FString& StructPath);
}
