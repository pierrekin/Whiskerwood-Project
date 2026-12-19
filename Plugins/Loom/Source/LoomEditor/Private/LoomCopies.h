#pragma once

#include "CoreMinimal.h"

/**
 * The assets in the copies of libraries that sources ask for with `mod`. Each is marked in its
 * build record, so a later build can tell those it no longer makes from everything else.
 */
struct FLoomCopies
{
	/** The build record of an asset in a copy, from the one it would have outside. */
	static FString MarkRecord(const FString& Record);

	/** Every asset under the folders that a build marked, loading all of them but those in Skip. */
	static TArray<FString> Find(const TSet<FString>& Folders, const TSet<FName>& Skip);

	/** Deletes assets that no source makes any more, but for those another asset still refers to. */
	static void Delete(TArray<FString> Unused);
};
