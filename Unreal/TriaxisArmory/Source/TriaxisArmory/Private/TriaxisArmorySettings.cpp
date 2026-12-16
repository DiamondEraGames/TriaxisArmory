// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmorySettings.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsPlatformMisc.h"
#include "Windows/WindowsHWrapper.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(TriaxisArmorySettings)

namespace TriaxisArmorySettingsLocals
{
	/** blender.exe of a command line such as "C:\...\blender-launcher.exe" "%1". */
	FString ExeOfCommand(const FString& Command)
	{
		FString Path;
		const FString Trimmed = Command.TrimStartAndEnd();
		if (Trimmed.StartsWith(TEXT("\"")))
		{
			const int32 End = Trimmed.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
			Path = End > 1 ? Trimmed.Mid(1, End - 1) : FString();
		}
		else
		{
			Trimmed.Split(TEXT(" "), &Path, nullptr);
			Path = Path.IsEmpty() ? Trimmed : Path;
		}
		if (Path.IsEmpty())
		{
			return FString();
		}
		const FString Exe = FPaths::Combine(FPaths::GetPath(Path), TEXT("blender.exe"));
		return FPaths::FileExists(Exe) ? Exe : FString();
	}

#if PLATFORM_WINDOWS
	/** The Blender Windows opens .blend files with (the user's choice first, then the class registration). */
	FString AssociatedBlender()
	{
		FString ProgId;
		FWindowsPlatformMisc::QueryRegKey(HKEY_CURRENT_USER, TEXT("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.blend\\UserChoice"), TEXT("ProgId"), ProgId);
		if (ProgId.IsEmpty())
		{
			FWindowsPlatformMisc::QueryRegKey(HKEY_CLASSES_ROOT, TEXT(".blend"), TEXT(""), ProgId);
		}
		if (ProgId.IsEmpty())
		{
			return FString();
		}
		FString Command;
		FWindowsPlatformMisc::QueryRegKey(HKEY_CLASSES_ROOT, *(ProgId + TEXT("\\shell\\open\\command")), TEXT(""), Command);
		return ExeOfCommand(Command);
	}
#endif

	/** The Blender version of blender.exe as major * 100 + minor (4.4 = 404), 0 when unknown. */
	int32 BlenderVersionOf(const FString& Exe)
	{
#if PLATFORM_WINDOWS
		const uint64 Packed = FWindowsPlatformMisc::GetFileVersion(Exe);
		const int32 Major = int32((Packed >> 48) & 0xffff);
		const int32 Minor = int32((Packed >> 32) & 0xffff);
		if (Major > 0)
		{
			return Major * 100 + Minor;
		}
#endif
		// Else the installer's folder name: ".../Blender 4.4/blender.exe".
		FString Folder = FPaths::GetCleanFilename(FPaths::GetPath(Exe));
		if (!Folder.RemoveFromStart(TEXT("Blender ")))
		{
			return 0;
		}
		FString MajorText;
		FString MinorText;
		if (!Folder.Split(TEXT("."), &MajorText, &MinorText))
		{
			return 0;
		}
		return FCString::Atoi(*MajorText) * 100 + FCString::Atoi(*MinorText);
	}

	/** Old enough that the add-on does not run in it (it needs slotted actions: Blender 4.4). */
	bool IsTooOld(const FString& Exe)
	{
		const int32 Version = BlenderVersionOf(Exe);
		return Version > 0 && Version < UTriaxisArmorySettings::MinBlenderVersion;
	}

	/** The newest "Blender X.Y" folder under Program Files\Blender Foundation. */
	FString NewestInstalledBlender()
	{
		FString ProgramFiles = FPlatformMisc::GetEnvironmentVariable(TEXT("ProgramFiles"));
		if (ProgramFiles.IsEmpty())
		{
			ProgramFiles = TEXT("C:/Program Files");
		}
		const FString Root = FPaths::Combine(ProgramFiles, TEXT("Blender Foundation"));
		TArray<FString> Folders;
		IFileManager::Get().FindFiles(Folders, *FPaths::Combine(Root, TEXT("Blender *")), false, true);
		FString Best;
		int32 BestMajor = -1;
		int32 BestMinor = -1;
		for (const FString& Folder : Folders)
		{
			FString Version = Folder;
			Version.RemoveFromStart(TEXT("Blender "));
			FString MajorText;
			FString MinorText;
			if (!Version.Split(TEXT("."), &MajorText, &MinorText))
			{
				MajorText = Version;
			}
			const int32 Major = FCString::Atoi(*MajorText);
			const int32 Minor = FCString::Atoi(*MinorText);
			const FString Exe = FPaths::Combine(Root, Folder, TEXT("blender.exe"));
			if (FPaths::FileExists(Exe) && (Major > BestMajor || (Major == BestMajor && Minor > BestMinor)))
			{
				Best = Exe;
				BestMajor = Major;
				BestMinor = Minor;
			}
		}
		return Best;
	}
}

FString UTriaxisArmorySettings::ResolveBlenderExecutable() const
{
	using namespace TriaxisArmorySettingsLocals;
	const FString Chosen = BlenderExecutable.FilePath.TrimStartAndEnd();
	if (!Chosen.IsEmpty() && FPaths::FileExists(Chosen))
	{
		return FPaths::ConvertRelativePathToFull(Chosen);
	}
	const FString FromEnv = FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_ARMORY_BLENDER"));
	if (!FromEnv.IsEmpty() && FPaths::FileExists(FromEnv))
	{
		return FromEnv;
	}
	const FString Newest = NewestInstalledBlender();
#if PLATFORM_WINDOWS
	// The Blender that opens .blend files, unless it is too old for the add-on and a newer one is installed.
	const FString Associated = AssociatedBlender();
	if (!Associated.IsEmpty() && (!IsTooOld(Associated) || Newest.IsEmpty() || IsTooOld(Newest)))
	{
		return Associated;
	}
#endif
	return Newest;
}

int32 UTriaxisArmorySettings::BlenderVersion(const FString& Exe)
{
	return TriaxisArmorySettingsLocals::BlenderVersionOf(Exe);
}

FString UTriaxisArmorySettings::AxisName(ETriaxisArmoryForwardAxis Axis)
{
	switch (Axis)
	{
	case ETriaxisArmoryForwardAxis::PlusX: return TEXT("+X");
	case ETriaxisArmoryForwardAxis::MinusX: return TEXT("-X");
	case ETriaxisArmoryForwardAxis::PlusY: return TEXT("+Y");
	case ETriaxisArmoryForwardAxis::MinusY: return TEXT("-Y");
	default: return TEXT("AUTO");
	}
}
