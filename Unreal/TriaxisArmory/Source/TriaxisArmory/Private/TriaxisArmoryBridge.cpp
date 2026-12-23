// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryBridge.h"

#include "TriaxisArmoryBlueprint.h"
#include "TriaxisArmoryFileDialog.h"
#include "TriaxisArmorySettings.h"
#include "TriaxisArmoryTransfer.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/MessageDialog.h"
#include "Dialog/SCustomDialog.h"
#include "Widgets/Text/STextBlock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Widgets/Notifications/SNotificationList.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

DEFINE_LOG_CATEGORY(LogTriaxisArmory);

#define LOCTEXT_NAMESPACE "TriaxisArmory"

namespace TriaxisArmoryBridgeLocals
{
	const UTriaxisArmorySettings& Settings()
	{
		return *GetDefault<UTriaxisArmorySettings>();
	}

	bool SaveJson(const TSharedRef<FJsonObject>& Object, const FString& Path)
	{
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		if (!FJsonSerializer::Serialize(Object, Writer))
		{
			return false;
		}
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		const FString TempPath = Path + TEXT(".tmp");
		if (!FFileHelper::SaveStringToFile(Text, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			return false;
		}
		return IFileManager::Get().Move(*Path, *TempPath, true, true);
	}

	TSharedPtr<FJsonObject> LoadJson(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return nullptr;
		}
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Object))
		{
			return nullptr;
		}
		return Object;
	}

	bool IsBlenderProcess(int32 Pid)
	{
		return Pid > 0 && FPlatformProcess::IsApplicationRunning(uint32(Pid))
			&& FPlatformProcess::GetApplicationName(uint32(Pid)).Contains(TEXT("blender"));
	}

	bool IsUnrealProcess(int32 Pid)
	{
		return Pid > 0 && FPlatformProcess::IsApplicationRunning(uint32(Pid))
			&& FPlatformProcess::GetApplicationName(uint32(Pid)).Contains(TEXT("UnrealEditor"));
	}

	FString NewId()
	{
		return FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")) + TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(6).ToLower();
	}

	FString Quote(const FString& Path)
	{
		return FString::Printf(TEXT("\"%s\""), *Path);
	}

	/**
	 * A path as Blender must get it: Windows separators. Unreal's normalized "//server/share/x.blend" (a network share)
	 * is a path relative to the open .blend for Blender ("//" prefix), so Blender would neither open nor save it.
	 */
	FString ForBlender(const FString& Path)
	{
		FString Result = FPaths::ConvertRelativePathToFull(Path);
		FPaths::MakePlatformFilename(Result);
		return Result;
	}

#if PLATFORM_WINDOWS
	struct FTitleSearch
	{
		FString Path;   // the .blend's full path, Windows separators
		FString Name;   // its file name
		bool bFound = false;
	};

	bool IsNameChar(TCHAR Char)
	{
		return FChar::IsAlnum(Char) || Char == TEXT('_') || Char == TEXT('-') || Char == TEXT('.');
	}

	/** Title shows Name as a whole file name (not "Old_Weapons.blend" for "Weapons.blend"). */
	bool HasFileName(const FString& Title, const FString& Name)
	{
		int32 From = 0;
		while (true)
		{
			const int32 At = Title.Find(Name, ESearchCase::IgnoreCase, ESearchDir::FromStart, From);
			if (At == INDEX_NONE)
			{
				return false;
			}
			const int32 End = At + Name.Len();
			if ((At == 0 || !IsNameChar(Title[At - 1])) && (End >= Title.Len() || !IsNameChar(Title[End])))
			{
				return true;
			}
			From = At + 1;
		}
	}

	/** A Blender window title shows this .blend: its full path when the title has one, else its file name. */
	bool TitleShowsFile(const FString& Title, const FTitleSearch& Search)
	{
		const bool bHasPath = Title.Contains(TEXT(":\\")) || Title.Contains(TEXT(":/")) || Title.Contains(TEXT("\\\\"));
		if (bHasPath)
		{
			FString Forward = Search.Path;
			Forward.ReplaceInline(TEXT("\\"), TEXT("/"));
			return Title.Contains(Search.Path, ESearchCase::IgnoreCase) || Title.Contains(Forward, ESearchCase::IgnoreCase);
		}
		return HasFileName(Title, Search.Name);
	}

	BOOL CALLBACK FindTitle(HWND Window, LPARAM Param)
	{
		FTitleSearch* Search = reinterpret_cast<FTitleSearch*>(Param);
		if (!::IsWindowVisible(Window) || ::GetWindow(Window, GW_OWNER) != nullptr)
		{
			return 1;
		}
		DWORD Pid = 0;
		::GetWindowThreadProcessId(Window, &Pid);
		if (!FPlatformProcess::GetApplicationName(uint32(Pid)).Contains(TEXT("blender")))
		{
			return 1;
		}
		TCHAR Title[1024] = { 0 };
		::GetWindowTextW(Window, Title, UE_ARRAY_COUNT(Title));
		if (TitleShowsFile(FString(Title), *Search))
		{
			Search->bFound = true;
			return 0;
		}
		return 1;
	}
#endif
}

FTriaxisArmoryBridge& FTriaxisArmoryBridge::Get()
{
	static FTriaxisArmoryBridge Instance;
	return Instance;
}

void FTriaxisArmoryBridge::Startup()
{
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FTriaxisArmoryBridge::Tick), 0.5f);
	}
	CleanOld();
}

void FTriaxisArmoryBridge::Shutdown()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
		IFileManager::Get().Delete(*BeatPath(), false, true, true);
	}
	for (FPending& Entry : Pending)
	{
		CloseProcess(Entry);
	}
}

FString FTriaxisArmoryBridge::GetBridgeDir() const
{
	if (!BridgeDirOverride.IsEmpty())
	{
		return BridgeDirOverride;
	}
	const FString FromEnv = FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_ARMORY_BRIDGE"));
	if (!FromEnv.IsEmpty())
	{
		return FPaths::ConvertRelativePathToFull(FromEnv);
	}
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("TriaxisArmory"), TEXT("Bridge")));
}

FString FTriaxisArmoryBridge::GetAddonDir() const
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("TriaxisArmory"));
	if (!Plugin.IsValid())
	{
		return FString();
	}
	// Fab wants a plugin's Python files in Content/Python, so the copy from there carries the add-on in that folder.
	const FString BaseDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
	const FString FromFab = FPaths::Combine(BaseDir, TEXT("Content"), TEXT("Python"), TEXT("Blender"));
	return FPaths::DirectoryExists(FromFab) ? FromFab : FPaths::Combine(BaseDir, TEXT("Resources"), TEXT("Blender"));
}

bool FTriaxisArmoryBridge::SamePath(const FString& A, const FString& B)
{
	FString Left = FPaths::ConvertRelativePathToFull(A);
	FString Right = FPaths::ConvertRelativePathToFull(B);
	FPaths::NormalizeFilename(Left);
	FPaths::NormalizeFilename(Right);
	return Left.Equals(Right, ESearchCase::IgnoreCase);
}

int32 FTriaxisArmoryBridge::FindLiveBlender(const FString& BlendFile) const
{
	using namespace TriaxisArmoryBridgeLocals;
	TArray<FString> Beats;
	IFileManager::Get().FindFiles(Beats, *FPaths::Combine(GetBlendersDir(), TEXT("*.json")), true, false);
	const double Now = double(FDateTime::UtcNow().ToUnixTimestamp());
	for (const FString& Beat : Beats)
	{
		const TSharedPtr<FJsonObject> Info = LoadJson(FPaths::Combine(GetBlendersDir(), Beat));
		if (!Info.IsValid())
		{
			continue;
		}
		int32 Pid = 0;
		double Time = 0.0;
		bool bBackground = false;
		bool bBusy = false;
		FString File;
		Info->TryGetNumberField(TEXT("pid"), Pid);
		Info->TryGetNumberField(TEXT("time"), Time);
		Info->TryGetBoolField(TEXT("background"), bBackground);
		Info->TryGetBoolField(TEXT("busy"), bBusy);
		Info->TryGetStringField(TEXT("file"), File);
		// A Blender busy with an import beats again only when it is done (its timers wait): it still has the file open
		// and takes the next request then. Treating it as gone would start a second Blender on the same file.
		const double MaxAge = bBusy ? 30.0 * 60.0 : 15.0;
		if (bBackground || File.IsEmpty() || Now - Time > MaxAge || !SamePath(File, BlendFile))
		{
			continue;
		}
		if (IsBlenderProcess(Pid))
		{
			return Pid;
		}
	}
	return 0;
}

bool FTriaxisArmoryBridge::IsOpenInAnyBlenderWindow(const FString& BlendFile) const
{
#if PLATFORM_WINDOWS
	TriaxisArmoryBridgeLocals::FTitleSearch Search;
	Search.Path = TriaxisArmoryBridgeLocals::ForBlender(BlendFile);
	Search.Name = FPaths::GetCleanFilename(BlendFile);
	::EnumWindows(&TriaxisArmoryBridgeLocals::FindTitle, reinterpret_cast<LPARAM>(&Search));
	return Search.bFound;
#else
	return false;
#endif
}

bool FTriaxisArmoryBridge::WriteRequest(const FString& Id, ETriaxisArmoryCategory Category, const FString& ExportDir, const FString& BlendFile, int32 TargetPid,
	FString& OutPath, FString& OutError) const
{
	using namespace TriaxisArmoryBridgeLocals;
	const TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("format"), TEXT("triaxis_armory_request"));
	Request->SetNumberField(TEXT("version"), 1);
	Request->SetStringField(TEXT("id"), Id);
	Request->SetStringField(TEXT("category"), TriaxisArmoryCategory::Id(Category));
	Request->SetStringField(TEXT("export_dir"), ExportDir);
	Request->SetStringField(TEXT("blend_file"), ForBlender(BlendFile));
	Request->SetBoolField(TEXT("create"), !FPaths::FileExists(BlendFile));
	// A Blender without a window must save (nobody else will); a live one saves when the setting says so.
	Request->SetBoolField(TEXT("save_after"), TargetPid == 0 || Settings().bSaveBlendAfterImport || !FPaths::FileExists(BlendFile));
	Request->SetNumberField(TEXT("target_pid"), TargetPid);
	Request->SetNumberField(TEXT("created_unix"), double(FDateTime::UtcNow().ToUnixTimestamp()));
	Request->SetNumberField(TEXT("unreal_pid"), FPlatformProcess::GetCurrentProcessId());
	Request->SetStringField(TEXT("project"), FApp::GetProjectName());
	Request->SetStringField(TEXT("bridge_dir"), GetBridgeDir());
	OutPath = FPaths::Combine(GetRequestsDir(), Id + TEXT(".json"));
	if (!SaveJson(Request, OutPath))
	{
		OutError = FString::Printf(TEXT("Cannot write %s"), *OutPath);
		return false;
	}
	return true;
}

bool FTriaxisArmoryBridge::LaunchBlender(const FString& RequestPath, const FString& BlendFile, bool bBackground, FString& OutMessage, uint32* OutPid, FProcHandle* OutHandle) const
{
	using namespace TriaxisArmoryBridgeLocals;
	const FString Exe = Settings().ResolveBlenderExecutable();
	if (Exe.IsEmpty())
	{
		OutMessage = TEXT("Blender was not found: install Blender 4.4 or newer, or set Editor Preferences > Plugins > TriaxisArmory > Blender Executable.");
		return false;
	}
	const int32 Version = UTriaxisArmorySettings::BlenderVersion(Exe);
	if (Version > 0 && Version < UTriaxisArmorySettings::MinBlenderVersion)
	{
		OutMessage = FString::Printf(TEXT("%s is Blender %d.%d; TriaxisArmory needs Blender 4.4 or newer. Install it, or set Editor Preferences > Plugins > TriaxisArmory > Blender Executable."),
			*Exe, Version / 100, Version % 100);
		return false;
	}
	const FString Script = FPaths::Combine(GetAddonDir(), TEXT("triaxis_armory_launch.py"));
	if (!FPaths::FileExists(Script))
	{
		OutMessage = FString::Printf(TEXT("The Blender add-on is missing: %s"), *Script);
		return false;
	}
	FString Args;
	FString ToRun = Exe;
	if (bBackground)
	{
		// No window, Blender's factory settings (other add-ons stay out of a headless import), quit when done.
		Args = TEXT("-b --factory-startup ");
	}
	else
	{
		// blender-launcher.exe starts Blender without its console window.
		const FString Launcher = FPaths::Combine(FPaths::GetPath(Exe), TEXT("blender-launcher.exe"));
		if (FPaths::FileExists(Launcher))
		{
			ToRun = Launcher;
		}
	}
	if (FPaths::FileExists(BlendFile))
	{
		Args += Quote(ForBlender(BlendFile)) + TEXT(" ");
	}
	Args += FString::Printf(TEXT("--python %s --"), *Quote(Script));
	if (!RequestPath.IsEmpty())
	{
		Args += FString::Printf(TEXT(" --ta-request %s"), *Quote(RequestPath));
	}
	Args += bBackground ? TEXT(" --ta-quit") : TEXT(" --ta-show");
	uint32 Pid = 0;
	FProcHandle Handle = FPlatformProcess::CreateProc(*ToRun, *Args, !bBackground, bBackground, bBackground, &Pid, 0, *FPaths::GetPath(Exe), nullptr);
	if (!Handle.IsValid())
	{
		OutMessage = FString::Printf(TEXT("Could not start %s"), *ToRun);
		return false;
	}
	if (OutPid)
	{
		*OutPid = Pid;
	}
	if (OutHandle)
	{
		*OutHandle = Handle;
	}
	else
	{
		FPlatformProcess::CloseProc(Handle);
	}
	UE_LOG(LogTriaxisArmory, Log, TEXT("Started %s %s"), *ToRun, *Args);
	return true;
}

bool FTriaxisArmoryBridge::ExportAndSend(const TArray<UObject*>& Meshes, ETriaxisArmoryCategory Category, const FString& BlendFile, ETriaxisArmoryDelivery Delivery,
	bool bShowProgress, FTriaxisArmoryExportResult& OutExport, FString& OutRequestId, FString& OutMessage)
{
	using namespace TriaxisArmoryBridgeLocals;
	const FString Id = NewId();
	OutRequestId = Id;
	const FString ExportDir = FPaths::Combine(GetExportsDir(), Id);
	if (!FTriaxisArmoryExporter::Export(Meshes, Category, ExportDir, GetTextureCacheDir(), OutExport, bShowProgress))
	{
		OutMessage = OutExport.bCancelled ? FString(TEXT("Export cancelled."))
			: FString::Printf(TEXT("Nothing could be exported: %s"), *FString::Join(OutExport.Errors, TEXT("; ")));
		return false;
	}

	const int32 LivePid = FindLiveBlender(BlendFile);
	ETriaxisArmoryDelivery Mode = Delivery;
	if (Mode == ETriaxisArmoryDelivery::Auto)
	{
		Mode = LivePid ? ETriaxisArmoryDelivery::Live
			: (Settings().bOpenBlenderAfterExport ? ETriaxisArmoryDelivery::Launch : ETriaxisArmoryDelivery::Background);
	}
	if (Mode == ETriaxisArmoryDelivery::Live && !LivePid)
	{
		OutMessage = FString::Printf(TEXT("No running Blender has %s open."), *ShortName(BlendFile));
		return false;
	}
	FString RequestPath;
	FString Error;
	if (!WriteRequest(Id, Category, ExportDir, BlendFile, Mode == ETriaxisArmoryDelivery::Live ? LivePid : 0, RequestPath, Error))
	{
		OutMessage = Error;
		return false;
	}
	const FString What = FString::Printf(TEXT("%d %s"), OutExport.ItemNames.Num(), *TriaxisArmoryCategory::Plural(Category));
	if (Mode == ETriaxisArmoryDelivery::RequestOnly)
	{
		OutMessage = FString::Printf(TEXT("Wrote the request for %s (%s)."), *What, *RequestPath);
		return true;
	}
	FPending& Entry = Pending.AddDefaulted_GetRef();
	Entry.Id = Id;
	Entry.BlendFile = BlendFile;
	Entry.RequestPath = RequestPath;
	Entry.Delivery = Mode;
	Entry.Category = Category;
	Entry.TargetPid = Mode == ETriaxisArmoryDelivery::Live ? LivePid : 0;
	Entry.SentTime = FPlatformTime::Seconds();
	Entry.What = What;
	Entry.bOpenWhenDone = Mode == ETriaxisArmoryDelivery::Launch;

	if (Mode == ETriaxisArmoryDelivery::Live)
	{
		OutMessage = FString::Printf(TEXT("Sent %s to the Blender that has %s open."), *What, *ShortName(BlendFile));
	}
	else if (Mode == ETriaxisArmoryDelivery::Launch || Mode == ETriaxisArmoryDelivery::Background)
	{
		// Either way a Blender without a window imports and saves first (no splash screen over a new file, nothing to
		// click); Launch then opens the saved file in Blender.
		if (HasBackgroundImport(BlendFile, Id))
		{
			// Another windowless Blender is importing into this .blend: two Blenders saving one file keep only one import.
			Entry.bQueued = true;
			OutMessage = FString::Printf(TEXT("Importing %s into %s after the import that is still running."), *What, *ShortName(BlendFile));
		}
		else
		{
			FString LaunchMessage;
			if (!StartBackground(Entry, LaunchMessage))
			{
				Pending.Pop();
				OutMessage = LaunchMessage;
				return false;
			}
			OutMessage = Mode == ETriaxisArmoryDelivery::Launch
				? FString::Printf(TEXT("Importing %s into %s; Blender opens it when it is saved."), *What, *ShortName(BlendFile))
				: FString::Printf(TEXT("Importing %s into %s in the background."), *What, *ShortName(BlendFile));
		}
	}
	UE_LOG(LogTriaxisArmory, Log, TEXT("%s (export %s)"), *OutMessage, *ExportDir);
	for (const FString& Note : OutExport.Notes)
	{
		UE_LOG(LogTriaxisArmory, Log, TEXT("  %s"), *Note);
	}
	for (const FString& ExportError : OutExport.Errors)
	{
		UE_LOG(LogTriaxisArmory, Warning, TEXT("  %s"), *ExportError);
	}
	return true;
}

bool FTriaxisArmoryBridge::HasBackgroundImport(const FString& BlendFile, const FString& ExceptId) const
{
	return Pending.ContainsByPredicate([&](const FPending& Entry)
	{
		return Entry.Id != ExceptId && (Entry.Delivery == ETriaxisArmoryDelivery::Launch || Entry.Delivery == ETriaxisArmoryDelivery::Background)
			&& SamePath(Entry.BlendFile, BlendFile);
	});
}

bool FTriaxisArmoryBridge::StartBackground(FPending& Entry, FString& OutMessage)
{
	CloseProcess(Entry);
	Entry.bQueued = false;
	Entry.SentTime = FPlatformTime::Seconds();
	return LaunchBlender(Entry.RequestPath, Entry.BlendFile, true, OutMessage, nullptr, &Entry.Process);
}

void FTriaxisArmoryBridge::CloseProcess(FPending& Entry)
{
	if (Entry.Process.IsValid())
	{
		FPlatformProcess::CloseProc(Entry.Process);
	}
}

void FTriaxisArmoryBridge::StartNextQueued(const FString& BlendFile)
{
	const bool bRunning = Pending.ContainsByPredicate([&](const FPending& Entry)
	{
		return !Entry.bQueued && (Entry.Delivery == ETriaxisArmoryDelivery::Launch || Entry.Delivery == ETriaxisArmoryDelivery::Background)
			&& SamePath(Entry.BlendFile, BlendFile);
	});
	if (bRunning)
	{
		return;
	}
	for (int32 Index = 0; Index < Pending.Num(); ++Index)
	{
		FPending& Entry = Pending[Index];
		if (!Entry.bQueued || !SamePath(Entry.BlendFile, BlendFile))
		{
			continue;
		}
		// The request again: the .blend may exist by now ("create" is decided when the Blender starts).
		FString RequestPath;
		FString Message;
		IFileManager::Get().Delete(*Entry.RequestPath);
		if (WriteRequest(Entry.Id, Entry.Category, FPaths::Combine(GetExportsDir(), Entry.Id), Entry.BlendFile, 0, RequestPath, Message))
		{
			Entry.RequestPath = RequestPath;
			if (StartBackground(Entry, Message))
			{
				UE_LOG(LogTriaxisArmory, Log, TEXT("Importing %s into %s now (it waited for the previous import)."), *Entry.What, *Entry.BlendFile);
				return;
			}
		}
		Notify(FString::Printf(TEXT("TriaxisArmory could not reach Blender: %s"), *Message), false, 12.0f);
		CloseProcess(Entry);
		Pending.RemoveAt(Index);
		--Index;
	}
}

bool FTriaxisArmoryBridge::RunBackgroundAndWait(const FString& RequestId, const FString& BlendFile, double TimeoutSeconds, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage)
{
	using namespace TriaxisArmoryBridgeLocals;
	const FString RequestPath = FPaths::Combine(GetRequestsDir(), RequestId + TEXT(".json"));
	FProcHandle Handle;
	if (!LaunchBlender(RequestPath, BlendFile, true, OutMessage, nullptr, &Handle))
	{
		return false;
	}
	const FString ResultPath = FPaths::Combine(GetResultsDir(), RequestId + TEXT(".json"));
	const double Start = FPlatformTime::Seconds();
	while (FPlatformProcess::IsProcRunning(Handle) && FPlatformTime::Seconds() - Start < TimeoutSeconds)
	{
		FPlatformProcess::Sleep(0.25f);
	}
	if (FPlatformProcess::IsProcRunning(Handle))
	{
		FPlatformProcess::TerminateProc(Handle, true);
		OutMessage = FString::Printf(TEXT("Blender did not finish within %.0f s"), TimeoutSeconds);
		FPlatformProcess::CloseProc(Handle);
		return false;
	}
	FPlatformProcess::CloseProc(Handle);
	Pending.RemoveAll([&RequestId](const FPending& Entry) { return Entry.Id == RequestId; });
	OutResult = LoadJson(ResultPath);
	if (!OutResult.IsValid())
	{
		OutMessage = TEXT("Blender ended without writing a result");
		return false;
	}
	OutMessage = OutResult->GetStringField(TEXT("summary"));
	return true;
}

void FTriaxisArmoryBridge::ExportSelection(const TArray<FAssetData>& Assets, ETriaxisArmoryCategory Category)
{
	using namespace TriaxisArmoryBridgeLocals;
	TArray<UObject*> Meshes;
	TArray<FString> Notes;
	FTriaxisArmoryExporter::CollectMeshes(Assets, Meshes, Notes);
	if (Meshes.Num() == 0)
	{
		FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("NothingSelected", "Select static or skeletal meshes in the Content Browser first, then right-click > TriaxisArmory."));
		return;
	}

	UTriaxisArmorySettings* MutableSettings = GetMutableDefault<UTriaxisArmorySettings>();
	FString DefaultFile = MutableSettings->LastBlendFile;
	if (DefaultFile.IsEmpty())
	{
		DefaultFile = FPaths::Combine(FPlatformProcess::UserDir(), TEXT("Weapons.blend"));
	}
	const FText Title = Category == ETriaxisArmoryCategory::Weapons
		? FText::Format(LOCTEXT("PickTitleWeapons", "TriaxisArmory: pick the .blend for {0} weapon(s) (an existing file or a new name)"), Meshes.Num())
		: FText::Format(LOCTEXT("PickTitleAttachments", "TriaxisArmory: pick the .blend with your weapons for {0} {1}"), Meshes.Num(), FText::FromString(TriaxisArmoryCategory::Plural(Category)));
	FString BlendFile;
	if (!TriaxisArmoryFileDialog::PickBlendFile(Title.ToString(), DefaultFile, BlendFile))
	{
		return;
	}
	MutableSettings->LastBlendFile = BlendFile;
	MutableSettings->SaveConfig();

	// A Blender without the add-on that has the file open would not see the import, and its next save would undo it.
	while (!FindLiveBlender(BlendFile) && IsOpenInAnyBlenderWindow(BlendFile))
	{
		if (FApp::IsUnattended())
		{
			UE_LOG(LogTriaxisArmory, Warning, TEXT("%s is open in a Blender without TriaxisArmory: export cancelled (unattended)."), *BlendFile);
			return;
		}
		// Try Again is the default (Enter); importing anyway must be a deliberate click.
		const TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
			.Title(LOCTEXT("OpenElsewhereTitle", "TriaxisArmory: the file is open in Blender"))
			.Content()
			[
				SNew(STextBlock)
				.WrapTextAt(560.0f)
				.Text(FText::Format(LOCTEXT("OpenElsewhere",
					"{0} looks open in a Blender that is not running TriaxisArmory.\n\n"
					"That Blender would not show the new items, and saving there would overwrite them.\n\n"
					"Save and close the file in that Blender, then click Try Again.\n"
					"(To skip this next time, open TriaxisArmory's Setup panel in that Blender and click Install in This Blender.)\n\n"
					"Import Anyway imports into the saved file now."), FText::FromString(ShortName(BlendFile))))
			]
			.Buttons({
				SCustomDialog::FButton(LOCTEXT("TryAgain", "Try Again")).SetPrimary(true).SetFocus(),
				SCustomDialog::FButton(LOCTEXT("ImportAnyway", "Import Anyway")),
				SCustomDialog::FButton(LOCTEXT("CancelExport", "Cancel"))
			});
		const int32 Pressed = Dialog->ShowModal();
		if (Pressed == 1)
		{
			break;
		}
		if (Pressed != 0)
		{
			return;   // Cancel or the window closed
		}
	}

	FTriaxisArmoryExportResult Export;
	Export.Notes = Notes;
	FString RequestId;
	FString Message;
	const bool bOk = ExportAndSend(Meshes, Category, BlendFile, ETriaxisArmoryDelivery::Auto, true, Export, RequestId, Message);
	FString Text = Message;
	if (bOk && Export.Errors.Num() > 0)
	{
		Text += FString::Printf(TEXT(" %d left out (see the Output Log)."), Export.Errors.Num());
	}
	if (bOk && TriaxisArmoryCategory::IsAttachment(Category) && !FPaths::FileExists(BlendFile))
	{
		Text += TEXT(" The file is new: export weapons into it too, every weapon gets these attachments.");
	}
	Notify(Text, bOk, bOk ? 6.0f : 10.0f);
}

void FTriaxisArmoryBridge::TakeResult(const FPending& Entry, const FString& ResultPath)
{
	using namespace TriaxisArmoryBridgeLocals;
	const TSharedPtr<FJsonObject> Result = LoadJson(ResultPath);
	if (!Result.IsValid())
	{
		return;
	}
	bool bOk = false;
	Result->TryGetBoolField(TEXT("ok"), bOk);
	FString Summary;
	Result->TryGetStringField(TEXT("summary"), Summary);
	const FString Text = FString::Printf(TEXT("Blender: %s (%s)"), *Summary, *ShortName(Entry.BlendFile));
	UE_LOG(LogTriaxisArmory, Log, TEXT("%s"), *Text);
	const TArray<TSharedPtr<FJsonValue>>* Messages = nullptr;
	if (Result->TryGetArrayField(TEXT("messages"), Messages))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Messages)
		{
			UE_LOG(LogTriaxisArmory, Warning, TEXT("  %s"), *Value->AsString());
		}
	}
	Notify(Text, bOk, bOk ? 6.0f : 12.0f);
	IFileManager::Get().Move(*FPaths::Combine(GetExportsDir(), Entry.Id, TEXT("result.json")), *ResultPath, true, true);
	if (bOk && Entry.bOpenWhenDone && HasBackgroundImport(Entry.BlendFile, Entry.Id))
	{
		// More imports into this file wait: open it after the last one (a Blender showing it now would miss them).
		for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
		{
			if (SamePath(Pending[Index].BlendFile, Entry.BlendFile))
			{
				Pending[Index].bOpenWhenDone = true;
				break;
			}
		}
	}
	else if (bOk && Entry.bOpenWhenDone)
	{
		FString Message;
		if (!OpenInBlender(Entry.BlendFile, Message))
		{
			Notify(Message, false, 10.0f);
		}
	}
}

bool FTriaxisArmoryBridge::OpenInBlender(const FString& BlendFile, FString& OutMessage) const
{
	if (FindLiveBlender(BlendFile) || IsOpenInAnyBlenderWindow(BlendFile))
	{
		return true;   // already showing in a Blender
	}
	if (!LaunchBlender(FString(), BlendFile, false, OutMessage))
	{
		return false;
	}
	UE_LOG(LogTriaxisArmory, Log, TEXT("Opening %s in Blender"), *BlendFile);
	return true;
}

bool FTriaxisArmoryBridge::Tick(float DeltaTime)
{
	const double Now = FPlatformTime::Seconds();
	if (TakesPart())
	{
		if (Now - LastBeat > 2.0)
		{
			LastBeat = Now;
			WriteBeat();
		}
		TakeSends();
	}
	TArray<FString> Freed;   // .blend files whose windowless import ended: their next queued import may start
	for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
	{
		FPending& Entry = Pending[Index];
		const FString ResultPath = FPaths::Combine(GetResultsDir(), Entry.Id + TEXT(".json"));
		if (FPaths::FileExists(ResultPath))
		{
			FPending Copy = Entry;
			Pending.RemoveAt(Index);
			CloseProcess(Copy);
			Freed.Add(Copy.BlendFile);
			TakeResult(Copy, ResultPath);
			continue;
		}
		if (Entry.bQueued)
		{
			continue;   // starts when the import before it ends
		}
		if (Entry.Process.IsValid() && !FPlatformProcess::IsProcRunning(Entry.Process) && !FPaths::FileExists(ResultPath))
		{
			// The windowless Blender quit without a result (it writes one before it quits, even for a failed import):
			// it never ran the import (a .blend from a newer Blender, a damaged file, a crash).
			int32 ExitCode = 0;
			FPlatformProcess::GetProcReturnCode(Entry.Process, &ExitCode);
			const FString Text = FString::Printf(TEXT("Blender closed without importing %s into %s (exit code %d): nothing was changed. ")
				TEXT("The file may be from a newer Blender than %s, or damaged. Blender's console says why."),
				*Entry.What, *ShortName(Entry.BlendFile), ExitCode, *GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable());
			UE_LOG(LogTriaxisArmory, Warning, TEXT("%s (request %s)"), *Text, *Entry.Id);
			Notify(Text, false, 15.0f);
			FPending Copy = Entry;
			Pending.RemoveAt(Index);
			CloseProcess(Copy);
			Freed.Add(Copy.BlendFile);
			continue;
		}
		const bool bRequestWaiting = FPaths::FileExists(Entry.RequestPath);
		if (Entry.Delivery == ETriaxisArmoryDelivery::Live && bRequestWaiting)
		{
			if (!TriaxisArmoryBridgeLocals::IsBlenderProcess(Entry.TargetPid))
			{
				// The Blender that had the file closed before taking the import: a new one opens the file and takes it.
				FString Message;
				FString Error;
				FString RequestPath;
				IFileManager::Get().Delete(*Entry.RequestPath);
				Entry.Delivery = ETriaxisArmoryDelivery::Launch;
				Entry.TargetPid = 0;
				Entry.SentTime = Now;
				if (WriteRequest(Entry.Id, Entry.Category, FPaths::Combine(GetExportsDir(), Entry.Id), Entry.BlendFile, 0, RequestPath, Error))
				{
					Entry.RequestPath = RequestPath;
				}
				if (Error.IsEmpty() && StartBackground(Entry, Message))
				{
					Entry.bOpenWhenDone = true;
					Notify(FString::Printf(TEXT("The Blender with %s closed before importing: opening it again with %s."), *ShortName(Entry.BlendFile), *Entry.What), true);
				}
				else
				{
					Notify(FString::Printf(TEXT("TriaxisArmory could not reach Blender: %s"), Error.IsEmpty() ? *Message : *Error), false, 12.0f);
					CloseProcess(Entry);
					Pending.RemoveAt(Index);
				}
				continue;
			}
			if (!Entry.bWarned && Now - Entry.SentTime > 20.0)
			{
				Entry.bWarned = true;
				Notify(FString::Printf(TEXT("Blender has not taken the import yet (it may be busy): it will import %s into %s when it is free."), *Entry.What, *ShortName(Entry.BlendFile)), true, 8.0f);
			}
		}
		if (Now - Entry.SentTime > 30.0 * 60.0)
		{
			UE_LOG(LogTriaxisArmory, Warning, TEXT("No answer from Blender for %s after 30 min: no longer waiting."), *Entry.Id);
			Notify(FString::Printf(TEXT("Blender has not answered about %s for 30 minutes: TriaxisArmory stopped waiting."), *ShortName(Entry.BlendFile)), false, 12.0f);
			FPending Copy = Entry;
			Pending.RemoveAt(Index);
			CloseProcess(Copy);
			Freed.Add(Copy.BlendFile);
		}
	}
	for (const FString& BlendFile : Freed)
	{
		StartNextQueued(BlendFile);
	}
	return true;
}

bool FTriaxisArmoryBridge::IsWatched(const TCHAR* CommandLine)
{
	for (const TCHAR* Unseen : { TEXT("unattended"), TEXT("RenderOffScreen"), TEXT("nullrhi"), TEXT("buildmachine") })
	{
		if (FParse::Param(CommandLine, Unseen))
		{
			return false;
		}
	}
	return true;
}

bool FTriaxisArmoryBridge::TakesPart() const
{
	static const bool bWatched = !IsRunningCommandlet() && IsWatched(FCommandLine::Get());
	return bWatched || !BridgeDirOverride.IsEmpty() || !FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_ARMORY_BRIDGE")).IsEmpty();
}

void FTriaxisArmoryBridge::WriteBeat() const
{
	using namespace TriaxisArmoryBridgeLocals;
	if (IsRunningCommandlet() || !FPaths::IsProjectFilePathSet())
	{
		return;
	}
	const TSharedRef<FJsonObject> Beat = MakeShared<FJsonObject>();
	Beat->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
	Beat->SetStringField(TEXT("project"), FApp::GetProjectName());
	Beat->SetStringField(TEXT("project_file"), FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
	Beat->SetStringField(TEXT("engine"), FString::Printf(TEXT("%d.%d"), FEngineVersion::Current().GetMajor(), FEngineVersion::Current().GetMinor()));
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("TriaxisArmory"));
	Beat->SetStringField(TEXT("plugin"), Plugin.IsValid() ? Plugin->GetDescriptor().VersionName : FString());
	Beat->SetBoolField(TEXT("takes_sends"), true);   // 1.3.0 and 1.3.1 lack it: their unseen editors beat too, so Blender skips them
	const double Unix = (FDateTime::UtcNow() - FDateTime(1970, 1, 1)).GetTotalSeconds();
	Beat->SetNumberField(TEXT("started"), Unix - (FPlatformTime::Seconds() - GStartTime));
	Beat->SetNumberField(TEXT("time"), Unix);
	SaveJson(Beat, BeatPath());
}

FString FTriaxisArmoryBridge::BeatPath() const
{
	return FPaths::Combine(GetUnrealsDir(), FString::Printf(TEXT("%u.json"), FPlatformProcess::GetCurrentProcessId()));
}

int32 FTriaxisArmoryBridge::TakeSends()
{
	using namespace TriaxisArmoryBridgeLocals;
	if (bBuildingSend || !GEditor || UE::IsSavingPackage(nullptr) || IsGarbageCollecting())
	{
		return 0;
	}
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *FPaths::Combine(GetToUnrealDir(), TEXT("*.json")), true, false);
	Names.Sort();
	int32 Taken = 0;
	for (const FString& Name : Names)
	{
		const FString Path = FPaths::Combine(GetToUnrealDir(), Name);
		const TSharedPtr<FJsonObject> Request = LoadJson(Path);
		FString Id;
		FString Folder;
		double TargetPid = 0.0;
		if (!Request.IsValid() || !Request->TryGetStringField(TEXT("id"), Id) || !Request->TryGetStringField(TEXT("folder"), Folder)
			|| !Request->TryGetNumberField(TEXT("target_pid"), TargetPid) || uint32(TargetPid) != FPlatformProcess::GetCurrentProcessId())
		{
			continue;   // another editor's
		}
		if (!IFileManager::Get().Delete(*Path, false, true))
		{
			continue;
		}
		UE_LOG(LogTriaxisArmory, Display, TEXT("Building the Blueprint of send %s from Blender"), *Id);
		TGuardValue<bool> Building(bBuildingSend, true);   // the progress window ticks this ticker too
		const FTriaxisBuildResult Built = TriaxisArmoryBlueprint::Build(Folder, true, !GIsAutomationTesting && !FApp::IsUnattended());
		const TSharedRef<FJsonObject> Answer = MakeShared<FJsonObject>();
		Answer->SetStringField(TEXT("id"), Id);
		Answer->SetBoolField(TEXT("ok"), Built.bOk);
		Answer->SetStringField(TEXT("summary"), Built.Summary);
		Answer->SetStringField(TEXT("blueprint"), Built.Blueprint ? Built.Blueprint->GetPathName() : FString());
		TArray<TSharedPtr<FJsonValue>> Messages;
		FString Text = Built.Summary;
		for (const FString& Message : Built.Messages)
		{
			Messages.Add(MakeShared<FJsonValueString>(Message));
			UE_LOG(LogTriaxisArmory, Warning, TEXT("%s"), *Message);
			Text += TEXT("\n") + Message;
		}
		Answer->SetArrayField(TEXT("messages"), Messages);
		SaveJson(Answer, FPaths::Combine(GetResultsDir(), Id + TEXT(".json")));
		if (Built.bOk)
		{
			UE_LOG(LogTriaxisArmory, Display, TEXT("%s"), *Built.Summary);
		}
		else
		{
			UE_LOG(LogTriaxisArmory, Warning, TEXT("%s"), *Built.Summary);
		}
		if (Built.bOk)
		{
			NotifyBuilt(Built.Blueprint, Text);
		}
		else
		{
			Notify(Text, false, 15.0f);
		}
		++Taken;
	}
	return Taken;
}

void FTriaxisArmoryBridge::Notify(const FString& Text, bool bSuccess, float Seconds) const
{
	if (!FSlateApplication::IsInitialized() || GIsAutomationTesting)
	{
		return;
	}
	FNotificationInfo Info(FText::FromString(Text));
	Info.ExpireDuration = Seconds;
	Info.bUseLargeFont = false;
	if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}
}

void FTriaxisArmoryBridge::NotifyBuilt(UBlueprint* Blueprint, const FString& Text) const
{
	if (!FSlateApplication::IsInitialized() || GIsAutomationTesting)
	{
		return;
	}
	FNotificationInfo Info(FText::FromString(Text));
	Info.ExpireDuration = 20.0f;
	Info.bUseLargeFont = false;
	Info.ButtonDetails.Add(FNotificationButtonInfo(NSLOCTEXT("TriaxisArmory", "BuiltToCharacter", "Add to Your Character..."),
		NSLOCTEXT("TriaxisArmory", "BuiltToCharacterTip", "Brings the weapons, arms and aiming of this Blueprint into your own character's Blueprint."),
		FSimpleDelegate::CreateLambda([Weak = TWeakObjectPtr<UBlueprint>(Blueprint)]()
		{
			TriaxisArmoryTransfer::OpenWindow(Weak.Get(), nullptr);
		}), SNotificationItem::CS_Success));
	if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Success);
	}
}

void FTriaxisArmoryBridge::CleanOld() const
{
	using namespace TriaxisArmoryBridgeLocals;
	IFileManager& Files = IFileManager::Get();
	const FDateTime Now = FDateTime::UtcNow();
	const FDateTime ExportLimit = Now - FTimespan::FromDays(FMath::Max(1, Settings().KeepExportDays));
	TArray<FString> Folders;
	Files.FindFiles(Folders, *FPaths::Combine(GetExportsDir(), TEXT("*")), false, true);
	for (const FString& Folder : Folders)
	{
		const FString Path = FPaths::Combine(GetExportsDir(), Folder);
		FDateTime Stamp = Files.GetTimeStamp(*FPaths::Combine(Path, TEXT("manifest.json")));
		if (Stamp == FDateTime::MinValue())
		{
			// No manifest: a cancelled or failed export. Its newest file says how old it is.
			TArray<FString> Inside;
			Files.FindFilesRecursive(Inside, *Path, TEXT("*"), true, false);
			for (const FString& File : Inside)
			{
				const FDateTime FileStamp = Files.GetTimeStamp(*File);
				Stamp = (Stamp == FDateTime::MinValue() || FileStamp > Stamp) ? FileStamp : Stamp;
			}
			if (Stamp == FDateTime::MinValue())
			{
				Stamp = Files.GetTimeStamp(*Path);   // an empty folder
			}
		}
		if (Stamp != FDateTime::MinValue() && Stamp < ExportLimit)
		{
			Files.DeleteDirectory(*Path, false, true);
		}
	}
	auto CleanFiles = [&Files](const FString& Dir, const FString& Wildcard, const FDateTime& Limit)
	{
		TArray<FString> Names;
		Files.FindFiles(Names, *FPaths::Combine(Dir, Wildcard), true, false);
		for (const FString& Name : Names)
		{
			const FString Path = FPaths::Combine(Dir, Name);
			if (Files.GetTimeStamp(*Path) < Limit)
			{
				Files.Delete(*Path);
			}
		}
	};
	CleanFiles(GetResultsDir(), TEXT("*.json"), Now - FTimespan::FromDays(2));
	CleanFiles(GetRequestsDir(), TEXT("*"), Now - FTimespan::FromDays(1));
	CleanFiles(GetTextureCacheDir(), TEXT("*.png"), Now - FTimespan::FromDays(30));
	CleanFiles(GetToUnrealDir(), TEXT("*"), Now - FTimespan::FromDays(1));
	TArray<FString> Beats;
	Files.FindFiles(Beats, *FPaths::Combine(GetUnrealsDir(), TEXT("*.json")), true, false);
	for (const FString& Beat : Beats)
	{
		if (!IsUnrealProcess(FCString::Atoi(*FPaths::GetBaseFilename(Beat))))   // an editor that ended without a word
		{
			Files.Delete(*FPaths::Combine(GetUnrealsDir(), Beat));
		}
	}
	Beats.Reset();
	Files.FindFiles(Beats, *FPaths::Combine(GetBlendersDir(), TEXT("*.json")), true, false);
	for (const FString& Beat : Beats)
	{
		const int32 Pid = FCString::Atoi(*FPaths::GetBaseFilename(Beat));
		if (!IsBlenderProcess(Pid))
		{
			Files.Delete(*FPaths::Combine(GetBlendersDir(), Beat));
		}
	}
}

#undef LOCTEXT_NAMESPACE
