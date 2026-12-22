// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryTransfer.h"

#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryParts.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetThumbnail.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/WorldSettings.h"
#include "GameMapsSettings.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/PackageName.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TriaxisArmory"

namespace TriaxisArmoryTransferWindowLocals
{
	UClass* NativeClassOf(const FAssetData& Asset)
	{
		FString Path;
		if (!Asset.GetTagValue(FBlueprintTags::NativeParentClassPath, Path))
		{
			return nullptr;
		}
		return FindObject<UClass>(nullptr, *FPackageName::ExportTextPathToObjectPath(Path));
	}

	bool IsPawn(const FAssetData& Asset)
	{
		const UClass* Class = NativeClassOf(Asset);
		return Class && Class->IsChildOf<APawn>();
	}

	/** The Blueprint from Blender saved last. */
	UBlueprint* LastFromBlender()
	{
		TArray<FAssetData> Assets;
		FARFilter Filter;
		Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;
		Filter.TagsAndValues.Add(TriaxisArmoryTransfer::FromBlenderTag);
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
		FAssetData Best;
		FDateTime BestTime = FDateTime::MinValue();
		for (const FAssetData& Asset : Assets)
		{
			const FDateTime Time = IFileManager::Get().GetTimeStamp(*FPackageName::LongPackageNameToFilename(Asset.PackageName.ToString(), FPackageName::GetAssetPackageExtension()));
			if (!Best.IsValid() || Time > BestTime)
			{
				Best = Asset;
				BestTime = Time;
			}
		}
		return Cast<UBlueprint>(Best.GetAsset());
	}

	/** The character the open level plays with, else the project's. */
	UBlueprint* ProjectCharacter()
	{
		const UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		const AWorldSettings* Settings = World ? World->GetWorldSettings() : nullptr;
		UClass* GameMode = Settings ? Settings->DefaultGameMode.Get() : nullptr;
		if (!GameMode)
		{
			GameMode = LoadClass<AGameModeBase>(nullptr, *UGameMapsSettings::GetGlobalDefaultGameMode(), nullptr, LOAD_NoWarn | LOAD_Quiet);
		}
		const AGameModeBase* Defaults = GameMode ? GameMode->GetDefaultObject<AGameModeBase>() : nullptr;
		UBlueprint* Character = Defaults && Defaults->DefaultPawnClass ? Cast<UBlueprint>(Defaults->DefaultPawnClass->ClassGeneratedBy) : nullptr;
		return Character && !TriaxisArmoryTransfer::IsFromBlender(Character) ? Character : nullptr;
	}
}

/** Two pickers, the few choices there are for this pair of Blueprints, what is going to happen, and Add. */
class STriaxisArmoryTransfer : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STriaxisArmoryTransfer) {}
		SLATE_ARGUMENT(UBlueprint*, Source)
		SLATE_ARGUMENT(UBlueprint*, Target)
		SLATE_EVENT(FSimpleDelegate, OnClose)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		OnClose = Args._OnClose;
		Thumbnails = MakeShared<FAssetThumbnailPool>(4);
		Source = Args._Source;
		Target = Args._Target;
		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
			.Padding(FMargin(16.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					Row(LOCTEXT("SourceRow", "From Blender"), Picker(true))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 0.0f)
				[
					Row(LOCTEXT("TargetRow", "Your character"), Picker(false))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 12.0f)
				[
					SNew(SSeparator)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SAssignNew(Choices, SVerticalBox)
				]
				+ SVerticalBox::Slot().FillHeight(1.0f).Padding(0.0f, 8.0f, 0.0f, 12.0f)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.LineHeightPercentage(1.15f)
					.Text(this, &STriaxisArmoryTransfer::Explanation)
					.ColorAndOpacity_Lambda([this]() { return bFailed || !Plan.Problem.IsEmpty() ? FStyleColors::Warning : FSlateColor::UseForeground(); })
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
						.Text(LOCTEXT("AddButton", "Add to Character"))
						.IsEnabled_Lambda([this]() { return Plan.Problem.IsEmpty(); })
						.OnClicked(this, &STriaxisArmoryTransfer::Add)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SButton)
						.Text(LOCTEXT("CancelButton", "Cancel"))
						.OnClicked_Lambda([this]() { OnClose.ExecuteIfBound(); return FReply::Handled(); })
					]
				]
			]
		];
		Refresh(NAME_None);
	}

private:
	static TSharedRef<SWidget> Row(const FText& Label, const TSharedRef<SWidget>& Content)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(120.0f)
				[
					SNew(STextBlock).Text(Label)
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				Content
			];
	}

	TSharedRef<SWidget> Picker(bool bSource)
	{
		TWeakObjectPtr<UBlueprint>& Picked = bSource ? Source : Target;
		return SNew(SObjectPropertyEntryBox)
			.AllowedClass(UBlueprint::StaticClass())
			.AllowClear(false)
			.DisplayThumbnail(true)
			.ThumbnailPool(Thumbnails)
			.ObjectPath_Lambda([&Picked]() { return Picked.IsValid() ? Picked->GetPathName() : FString(); })
			.OnShouldFilterAsset_Lambda([bSource](const FAssetData& Asset)
			{
				const bool bFromBlender = TriaxisArmoryTransfer::IsFromBlender(Asset);
				return bSource ? !bFromBlender : bFromBlender || !TriaxisArmoryTransferWindowLocals::IsPawn(Asset);
			})
			.OnObjectChanged_Lambda([this, &Picked](const FAssetData& Asset)
			{
				Picked = Cast<UBlueprint>(Asset.GetAsset());
				Refresh(NAME_None);
			});
	}

	/** A new pair, or another camera: what fits it, and the choices there are for it. */
	void Refresh(FName Camera)
	{
		bFailed = false;
		Plan = TriaxisArmoryTransfer::PlanWith(Source.Get(), Target.Get(), Camera);
		HolderItems.Reset();
		CameraItems.Reset();
		for (const FTriaxisHolder& Holder : Plan.Holders)
		{
			HolderItems.Add(MakeShared<FTriaxisHolder>(Holder));
		}
		for (const FName Name : Plan.Cameras)
		{
			CameraItems.Add(MakeShared<FName>(Name));
		}
		Choices->ClearChildren();
		if (!Plan.Problem.IsEmpty())
		{
			return;
		}
		Choices->AddSlot().AutoHeight()
		[
			Row(LOCTEXT("HeldBy", "Held by"),
				SNew(SComboBox<TSharedPtr<FTriaxisHolder>>)
				.OptionsSource(&HolderItems)
				.OnGenerateWidget_Lambda([](TSharedPtr<FTriaxisHolder> Item) { return SNew(STextBlock).Text(TriaxisArmoryTransfer::LabelOf(*Item)); })
				.OnSelectionChanged_Lambda([this](TSharedPtr<FTriaxisHolder> Item, ESelectInfo::Type)
				{
					if (Item.IsValid())
					{
						Plan.Options.Holder = *Item;
						bFailed = false;
					}
				})
				[
					SNew(STextBlock).Text_Lambda([this]() { return TriaxisArmoryTransfer::LabelOf(Plan.Options.Holder); })
				])
		];
		if (CameraItems.Num() > 1)
		{
			Choices->AddSlot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 0.0f)
			[
				Row(LOCTEXT("CameraRow", "Camera"),
					SNew(SComboBox<TSharedPtr<FName>>)
					.OptionsSource(&CameraItems)
					.OnGenerateWidget_Lambda([](TSharedPtr<FName> Item) { return SNew(STextBlock).Text(FText::FromName(*Item)); })
					.OnSelectionChanged_Lambda([this](TSharedPtr<FName> Item, ESelectInfo::Type How)
					{
						if (Item.IsValid() && *Item != Plan.Options.Camera)
						{
							Refresh(*Item);
						}
					})
					[
						SNew(STextBlock).Text_Lambda([this]() { return FText::FromName(Plan.Options.Camera); })
					])
			];
		}
		if (!Plan.CanHide.IsNone())
		{
			Check(FText::Format(LOCTEXT("HideCheck", "Hide {0} from the player"), FText::FromName(Plan.CanHide)),
				LOCTEXT("HideTip", "The character's own arms or body, so the player sees the arms from Blender alone. It stays in the Blueprint, and its animations keep running."),
				[this]() { return !Plan.Options.Hide.IsNone(); }, [this](bool bOn) { Plan.Options.Hide = bOn ? Plan.CanHide : NAME_None; },
				[this]() { return Plan.Options.Holder.Kind == FTriaxisHolder::EKind::Arms; });
		}
		if (!Plan.Options.Camera.IsNone())
		{
			Check(LOCTEXT("AimCheck", "Aim with the right mouse button"),
				LOCTEXT("AimTip", "Adds the Weapon Aim component. Its Aim Key and Aim Time can be changed on it, and its Aim In and Aim Out functions work from your own input."),
				[this]() { return Plan.Options.bAim; }, [this](bool bOn) { Plan.Options.bAim = bOn; }, nullptr);
			Check(LOCTEXT("FovCheck", "Use Blender's field of view"),
				LOCTEXT("FovTip", "The camera shows the arms and weapons exactly as Blender's game view does."),
				[this]() { return Plan.Options.bFieldOfView; }, [this](bool bOn) { Plan.Options.bFieldOfView = bOn; }, nullptr);
		}
	}

	void Check(const FText& Label, const FText& Tip, TFunction<bool()> IsOn, TFunction<void(bool)> Set, TFunction<bool()> Shows)
	{
		Choices->AddSlot().AutoHeight().Padding(120.0f, 8.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.ToolTipText(Tip)
			.Visibility_Lambda([Shows]() { return !Shows || Shows() ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsChecked_Lambda([IsOn]() { return IsOn() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Set](ECheckBoxState State) { Set(State == ECheckBoxState::Checked); })
			[
				SNew(STextBlock).Text(Label).Margin(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
			]
		];
	}

	FText Explanation() const
	{
		if (bFailed)
		{
			return FText::FromString(Result.Summary);
		}
		if (!Plan.Problem.IsEmpty())
		{
			return FText::FromString(Plan.Problem);
		}
		return FText::Join(FText::FromString(TEXT("\n")), TriaxisArmoryTransfer::Describe(Plan, Plan.Options));
	}

	FReply Add()
	{
		Result = TriaxisArmoryTransfer::Apply(Plan.Options);
		bFailed = !Result.bOk;
		if (bFailed)
		{
			UE_LOG(LogTriaxisArmory, Warning, TEXT("%s"), *Result.Summary);
			return FReply::Handled();
		}
		UE_LOG(LogTriaxisArmory, Display, TEXT("%s"), *Result.Summary);
		FString Text = Result.Summary;
		for (const FString& Message : Result.Messages)
		{
			UE_LOG(LogTriaxisArmory, Warning, TEXT("%s"), *Message);
			Text += TEXT("\n") + Message;
		}
		FTriaxisArmoryBridge::Get().Notify(Text, true, Result.Messages.Num() > 0 ? 15.0f : 8.0f);
		UBlueprint* Done = Target.Get();
		OnClose.ExecuteIfBound();
		if (Done && GEditor && !GIsAutomationTesting)
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Done);
		}
		return FReply::Handled();
	}

	FSimpleDelegate OnClose;
	TSharedPtr<FAssetThumbnailPool> Thumbnails;
	TWeakObjectPtr<UBlueprint> Source;
	TWeakObjectPtr<UBlueprint> Target;
	FTriaxisTransferPlan Plan;
	FTriaxisTransferResult Result;
	bool bFailed = false;
	TArray<TSharedPtr<FTriaxisHolder>> HolderItems;
	TArray<TSharedPtr<FName>> CameraItems;
	TSharedPtr<SVerticalBox> Choices;
};

TSharedRef<SWidget> TriaxisArmoryTransfer::MakeContent(UBlueprint* Source, UBlueprint* Target, FSimpleDelegate OnClose)
{
	return SNew(STriaxisArmoryTransfer).Source(Source).Target(Target).OnClose(OnClose);
}

void TriaxisArmoryTransfer::OpenWindow(UBlueprint* Source, UBlueprint* Target)
{
	using namespace TriaxisArmoryTransferWindowLocals;
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	Source = Source ? Source : LastFromBlender();
	Target = Target ? Target : ProjectCharacter();
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("TransferTitle", "Add Weapons to a Character"))
		.ClientSize(FVector2D(560.0, 440.0))
		.SupportsMaximize(false)
		.SupportsMinimize(false);
	const TWeakPtr<SWindow> Weak = Window;
	Window->SetContent(MakeContent(Source, Target, FSimpleDelegate::CreateLambda([Weak]()
	{
		if (const TSharedPtr<SWindow> Open = Weak.Pin())
		{
			Open->RequestDestroyWindow();
		}
	})));
	const TSharedPtr<SWindow> Parent = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame")).GetParentWindow();
	if (Parent.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, Parent.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}
}

#undef LOCTEXT_NAMESPACE
