#include "TakeoutCustomSerializers.h"

namespace TakeoutCustomSerializers
{
	static TMap<FString, FStructSerializeFn>& GetRegistry()
	{
		static TMap<FString, FStructSerializeFn> Registry;
		return Registry;
	}

	void RegisterStructSerializer(const FString& StructPath, FStructSerializeFn SerializeFn)
	{
		if (!StructPath.IsEmpty() && SerializeFn != nullptr)
		{
			GetRegistry().Add(StructPath, SerializeFn);
		}
	}

	void UnregisterStructSerializer(const FString& StructPath)
	{
		GetRegistry().Remove(StructPath);
	}

	FStructSerializeFn FindStructSerializer(const FString& StructPath)
	{
		if (const FStructSerializeFn* Found = GetRegistry().Find(StructPath))
		{
			return *Found;
		}
		return nullptr;
	}
}
