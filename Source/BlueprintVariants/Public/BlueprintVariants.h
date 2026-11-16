#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogBlueprintVariants, Log, All);

class FBlueprintVariantsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};
