// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "TriaxisArmoryExporter.h"

class FJsonObject;

DECLARE_LOG_CATEGORY_EXTERN(LogTriaxisArmory, Log, All);

/** How an export reaches Blender. */
enum class ETriaxisArmoryDelivery : uint8
{
	/** A Blender that has the .blend open takes it; else Settings decide between Launch and Background. */
	Auto,
	/** The running Blender that has the .blend open imports it now. */
	Live,
	/** A Blender without a window imports it and saves the file, then Blender opens the file to show it. */
	Launch,
	/** A Blender without a window imports it and saves the file. */
	Background,
	/** Only the export and its request are written (tests run Blender themselves: RunBackgroundAndWait). */
	RequestOnly,
};

/**
 * TriaxisArmory's Unreal side. One bridge folder per Windows user,
 * shared by every project and every Blender with the add-on:
 *
 *   %LOCALAPPDATA%/TriaxisArmory/Bridge  ($TRIAXIS_ARMORY_BRIDGE overrides)
 *     Blenders/<pid>.json   each running Blender with the add-on: its open .blend, every 2 s
 *     Requests/<id>.json    an import for one Blender (target_pid) or for the Blender started with it
 *     Exports/<id>/         the export (manifest.json, item_<n>.ckmesh)
 *     TextureCache/         textures as PNG, one per texture version, reused by later exports
 *     Results/<id>.json     what Blender did; shown here as a notification
 *   and the way back, Blender's Send to Unreal:
 *     Unreals/<pid>.json    each Unreal editor somebody has open, with the plugin: its project, every 2 s
 *     Sends/<id>/           what Blender sends (TriaxisArmorySend.h)
 *     ToUnreal/<id>.json    the request: which editor (target_pid) builds which send; its answer goes to Results
 */
class FTriaxisArmoryBridge
{
public:
	static FTriaxisArmoryBridge& Get();

	void Startup();
	void Shutdown();

	/** The whole menu action: pick the .blend, export the selected meshes and hand them to Blender (dialogs, toasts). */
	void ExportSelection(const TArray<FAssetData>& Assets, ETriaxisArmoryCategory Category);

	/** Exports Meshes and sends them to Blender for BlendFile. OutRequestId names the request (its result arrives later). */
	bool ExportAndSend(const TArray<UObject*>& Meshes, ETriaxisArmoryCategory Category, const FString& BlendFile, ETriaxisArmoryDelivery Delivery,
		bool bShowProgress, FTriaxisArmoryExportResult& OutExport, FString& OutRequestId, FString& OutMessage);

	/** Tests: runs a background Blender on a request and waits for its result (seconds). */
	bool RunBackgroundAndWait(const FString& RequestId, const FString& BlendFile, double TimeoutSeconds, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage);

	/** Tests: stop waiting for a request's answer (no notification, no Blender opened for it). */
	void ForgetPending(const FString& RequestId)
	{
		for (FPending& Entry : Pending)
		{
			if (Entry.Id == RequestId)
			{
				CloseProcess(Entry);
			}
		}
		Pending.RemoveAll([&RequestId](const FPending& Entry) { return Entry.Id == RequestId; });
	}

	/** The pid of a running Blender (with the add-on) that has BlendFile open, else 0. */
	int32 FindLiveBlender(const FString& BlendFile) const;
	/** A Blender window whose title names BlendFile (a Blender without the add-on may have it open). */
	bool IsOpenInAnyBlenderWindow(const FString& BlendFile) const;

	FString GetBridgeDir() const;
	/** Tests: a bridge folder of their own, so a Blender the user has open never sees their requests. Empty restores the default. */
	void SetBridgeDirOverride(const FString& Dir) { BridgeDirOverride = Dir; }
	/** The folder with the Blender add-on and its launch script, absolute: Resources/Blender, or Content/Python/Blender in the copy from Fab. */
	FString GetAddonDir() const;
	FString GetExportsDir() const { return FPaths::Combine(GetBridgeDir(), TEXT("Exports")); }
	FString GetRequestsDir() const { return FPaths::Combine(GetBridgeDir(), TEXT("Requests")); }
	FString GetResultsDir() const { return FPaths::Combine(GetBridgeDir(), TEXT("Results")); }
	FString GetBlendersDir() const { return FPaths::Combine(GetBridgeDir(), TEXT("Blenders")); }
	FString GetUnrealsDir() const { return FPaths::Combine(GetBridgeDir(), TEXT("Unreals")); }
	FString GetToUnrealDir() const { return FPaths::Combine(GetBridgeDir(), TEXT("ToUnreal")); }
	FString GetTextureCacheDir() const { return FPaths::Combine(GetBridgeDir(), TEXT("TextureCache")); }

	void Notify(const FString& Text, bool bSuccess, float Seconds = 6.0f) const;
	/** A finished send: its Blueprint can go into a character from here. */
	void NotifyBuilt(class UBlueprint* Blueprint, const FString& Text) const;

	/**
	 * Whether a command line belongs to an editor somebody looks at. Editors that scripts, tests and build machines run
	 * (-unattended, -RenderOffScreen, -nullrhi, -buildmachine) are not: the user would never see what is built there.
	 */
	static bool IsWatched(const TCHAR* CommandLine);
	/** This editor shows up in Blender and takes its sends: a watched one, or any with a bridge folder of its own. */
	bool TakesPart() const;
	/** Tells Blender that this editor is open (Unreals/<pid>.json). */
	void WriteBeat() const;
	FString BeatPath() const;
	/** Builds the sends Blender addressed to this editor and answers them. Returns how many. */
	int32 TakeSends();

	/** "Weapons.blend" style display of a path. */
	static FString ShortName(const FString& Path) { return FPaths::GetCleanFilename(Path); }
	static bool SamePath(const FString& A, const FString& B);

private:
	struct FPending
	{
		FString Id;
		FString BlendFile;
		FString RequestPath;
		ETriaxisArmoryDelivery Delivery = ETriaxisArmoryDelivery::Launch;
		ETriaxisArmoryCategory Category = ETriaxisArmoryCategory::Weapons;
		int32 TargetPid = 0;
		double SentTime = 0.0;
		bool bWarned = false;
		/** Open the .blend in Blender (with a window) once the import is saved. */
		bool bOpenWhenDone = false;
		/** Waits for an earlier windowless import into the same .blend (two Blenders saving one file lose one import). */
		bool bQueued = false;
		/** The windowless Blender doing this import (Launch / Background): its exit without a result is reported. */
		FProcHandle Process;
		FString What;
	};

	bool Tick(float DeltaTime);
	/** A windowless import into BlendFile is running or waiting (not counting the entry with ExceptId). */
	bool HasBackgroundImport(const FString& BlendFile, const FString& ExceptId) const;
	/** Starts the oldest queued import for BlendFile (its request is written again: the file may exist by now). */
	void StartNextQueued(const FString& BlendFile);
	/** Starts the windowless Blender of Entry; false (OutMessage) when it cannot start. */
	bool StartBackground(FPending& Entry, FString& OutMessage);
	static void CloseProcess(FPending& Entry);
	bool WriteRequest(const FString& Id, ETriaxisArmoryCategory Category, const FString& ExportDir, const FString& BlendFile, int32 TargetPid, FString& OutPath, FString& OutError) const;
	bool LaunchBlender(const FString& RequestPath, const FString& BlendFile, bool bBackground, FString& OutMessage, uint32* OutPid = nullptr, FProcHandle* OutHandle = nullptr) const;
	/** Opens BlendFile in Blender with a window and the add-on (unless a Blender already shows it). */
	bool OpenInBlender(const FString& BlendFile, FString& OutMessage) const;
	void TakeResult(const FPending& Pending, const FString& ResultPath);
	void CleanOld() const;

	FTSTicker::FDelegateHandle TickHandle;
	double LastBeat = 0.0;
	bool bBuildingSend = false;
	FString BridgeDirOverride;
	TArray<FPending> Pending;
};
