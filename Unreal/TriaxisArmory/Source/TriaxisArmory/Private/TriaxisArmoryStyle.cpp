// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"

TSharedPtr<FSlateStyleSet> FTriaxisArmoryStyle::StyleSet;
const FName FTriaxisArmoryStyle::IconName(TEXT("TriaxisArmory.Icon"));

FName FTriaxisArmoryStyle::GetStyleSetName()
{
	static const FName Name(TEXT("TriaxisArmoryStyle"));
	return Name;
}

void FTriaxisArmoryStyle::Initialize()
{
	if (StyleSet.IsValid())
	{
		return;
	}
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("TriaxisArmory"));
	if (!Plugin.IsValid())
	{
		return;
	}
	StyleSet = MakeShared<FSlateStyleSet>(GetStyleSetName());
	StyleSet->SetContentRoot(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources")));
	StyleSet->Set(IconName, new FSlateImageBrush(StyleSet->RootToContentDir(TEXT("Icon128"), TEXT(".png")), FVector2D(16.0, 16.0)));
	StyleSet->Set(TEXT("TriaxisArmory.Icon.Large"), new FSlateImageBrush(StyleSet->RootToContentDir(TEXT("Icon128"), TEXT(".png")), FVector2D(40.0, 40.0)));
	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet);
}

void FTriaxisArmoryStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet);
		StyleSet.Reset();
	}
}
