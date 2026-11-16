#pragma once

#include "CoreMinimal.h"

class UWorld;

namespace BlueprintVariants
{
	// Shows an in-game notification (the game's HUD notification, restyled with a title banner in colour slot 0's
	// primary colour) to the world's first local player. Message line breaks: "\n" (converted to "\r\n").
	// Returns false (and logs why) if it couldn't be shown; styling failures still show the plain notification.
	bool PushNotification(UWorld* World, const FString& Title, const FString& Message);
}
