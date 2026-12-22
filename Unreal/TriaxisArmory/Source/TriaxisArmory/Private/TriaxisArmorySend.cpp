// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmorySend.h"

#include "TriaxisArmoryMeshFile.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

const FName TriaxisArmorySend::WeaponBone(TEXT("TA_Weapon"));

namespace TriaxisArmorySendLocals
{
	TSharedPtr<FJsonObject> ReadJson(const FString& Text)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		return FJsonSerializer::Deserialize(Reader, Object) ? Object : nullptr;
	}

	FString Text(const FJsonObject& Object, const TCHAR* Field)
	{
		FString Value;
		Object.TryGetStringField(Field, Value);
		return Value;
	}

	double Number(const FJsonObject& Object, const TCHAR* Field, double Default)
	{
		double Value = Default;
		return Object.TryGetNumberField(Field, Value) && FMath::IsFinite(Value) ? Value : Default;
	}

	bool Flag(const FJsonObject& Object, const TCHAR* Field)
	{
		bool bValue = false;
		return Object.TryGetBoolField(Field, bValue) && bValue;
	}

	/** Count finite numbers of an array field. */
	bool Numbers(const FJsonObject& Object, const TCHAR* Field, int32 Count, TArray<double>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object.TryGetArrayField(Field, Values) || Values->Num() < Count)
		{
			return false;
		}
		Out.Reset(Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			double Value = 0.0;
			if (!(*Values)[Index].IsValid() || !(*Values)[Index]->TryGetNumber(Value) || !FMath::IsFinite(Value))
			{
				return false;
			}
			Out.Add(Value);
		}
		return true;
	}

	FLinearColor Color(const FJsonObject& Object, const TCHAR* Field, const FLinearColor& Default)
	{
		TArray<double> V;
		return Numbers(Object, Field, 3, V) ? FLinearColor(float(V[0]), float(V[1]), float(V[2])) : Default;
	}

	/** A direction or point in Blender's axes; bPoint: metres to centimetres. */
	FVector Vector(const FJsonObject& Object, const TCHAR* Field, const FVector& Default, bool bPoint)
	{
		TArray<double> V;
		if (!Numbers(Object, Field, 3, V))
		{
			return Default;
		}
		const double Scale = bPoint ? 1.0 / TriaxisArmoryMesh::BlenderPerUnreal : 1.0;
		return FVector(V[0], -V[1], V[2]) * Scale;
	}

	bool Place(const FJsonObject& Object, const TCHAR* Field, FTransform& Out)
	{
		TArray<double> V;
		if (!Numbers(Object, Field, 16, V))
		{
			return false;
		}
		Out = TriaxisArmoryMesh::TransformFromBlenderMatrix(V.GetData());
		return true;
	}

	/** A camera's matrix has X along its view, Y to its left and Z up: Unreal's camera axes once Y is mirrored. */
	bool View(const FJsonObject& Object, const TCHAR* Field, FTransform& Out)
	{
		if (!Place(Object, Field, Out))
		{
			return false;
		}
		Out.SetScale3D(FVector::OneVector);
		return true;
	}

	void ReadMaterial(const FJsonObject& Object, FTriaxisSendMaterial& Out)
	{
		Out.Name = Text(Object, TEXT("name"));
		Out.UnrealPath = Text(Object, TEXT("unreal"));
		Out.BaseColor = Color(Object, TEXT("base_color"), Out.BaseColor);
		Out.Roughness = float(Number(Object, TEXT("roughness"), Out.Roughness));
		Out.Metallic = float(Number(Object, TEXT("metallic"), Out.Metallic));
		Out.Alpha = float(Number(Object, TEXT("alpha"), Out.Alpha));
		Out.Emissive = Color(Object, TEXT("emissive"), Out.Emissive) * float(Number(Object, TEXT("emissive_strength"), 0.0));
		Out.BlendMode = Text(Object, TEXT("blend_mode"));
		Out.bTwoSided = Flag(Object, TEXT("two_sided"));
		const TSharedPtr<FJsonObject>* Textures = nullptr;
		if (Object.TryGetObjectField(TEXT("textures"), Textures))
		{
			for (const auto& Pair : (*Textures)->Values)
			{
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(Entry))
				{
					continue;
				}
				FTriaxisSendTexture Texture;
				Texture.File = FPaths::GetCleanFilename(Text(**Entry, TEXT("file")));
				Texture.bSRGB = Flag(**Entry, TEXT("srgb"));
				Texture.Channel = Text(**Entry, TEXT("channel"));
				Texture.bInvert = Flag(**Entry, TEXT("invert"));
				Texture.bDirectX = Flag(**Entry, TEXT("directx"));
				if (!Texture.File.IsEmpty())
				{
					Out.Textures.Add(FString(Pair.Key), Texture);
				}
			}
		}
	}

	void ReadWeapon(const FJsonObject& Object, FTriaxisSendWeapon& Out)
	{
		Out.Asset = Text(Object, TEXT("asset"));
		Out.Name = Text(Object, TEXT("name"));
		Place(Object, TEXT("matrix"), Out.Place);
		TArray<double> Scale;
		const FVector WeaponScale = Numbers(Object, TEXT("scale"), 3, Scale) ? FVector(Scale[0], Scale[1], Scale[2]) : FVector::OneVector;
		Out.Place.SetScale3D(WeaponScale);
		Out.Hand = FName(*Text(Object, TEXT("hand")));
		TArray<double> InHand;
		if (!Out.Hand.IsNone() && Numbers(Object, TEXT("hand_matrix"), 16, InHand))
		{
			// Relative to the hand bone with Blender's bone axes (its Y along the bone): the same with Unreal's.
			static const double Identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
			const FTransform Bone = TriaxisArmoryMesh::BoneTransformFromBlenderMatrix(Identity);
			Out.InHand = TriaxisArmoryMesh::TransformFromBlenderMatrix(InHand.GetData()).GetRelativeTransform(Bone);
			Out.InHand.SetScale3D(WeaponScale);
		}
		else
		{
			Out.Hand = NAME_None;
		}
		Out.Forward = Vector(Object, TEXT("forward"), Out.Forward, false);
		Out.Up = Vector(Object, TEXT("up"), Out.Up, false);
		Out.Grip = Vector(Object, TEXT("grip"), Out.Grip, true);
		View(Object, TEXT("hip_view"), Out.HipView);
		Out.HipFOV = float(Number(Object, TEXT("hip_fov"), 90.0));
		Out.bHasAim = View(Object, TEXT("aimed_view"), Out.AimedView);
		Out.AimedFOV = float(Number(Object, TEXT("aimed_fov"), Out.HipFOV));
		Out.Sight = Text(Object, TEXT("sight"));
		Out.bMovesInHand = Flag(Object, TEXT("weapon_moves"));
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object.TryGetArrayField(TEXT("parts"), Values))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				FString Part;
				if (Value.IsValid() && Value->TryGetString(Part) && !Part.IsEmpty())
				{
					Out.Parts.Add(Part);
				}
			}
		}
		if (Object.TryGetArrayField(TEXT("attachments"), Values))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				FTriaxisSendAttachment Attachment;
				if (Value.IsValid() && Value->TryGetObject(Entry) && Place(**Entry, TEXT("matrix"), Attachment.Place))
				{
					Attachment.Asset = Text(**Entry, TEXT("asset"));
					Attachment.Name = Text(**Entry, TEXT("name"));
					Attachment.Category = Text(**Entry, TEXT("category"));
					Out.Attachments.Add(Attachment);
				}
			}
		}
		if (Object.TryGetArrayField(TEXT("animations"), Values))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				if (Value.IsValid() && Value->TryGetObject(Entry))
				{
					FTriaxisSendAnimation& Animation = Out.Animations.AddDefaulted_GetRef();
					Animation.Name = Text(**Entry, TEXT("name"));
					Animation.Frames = int32(Number(**Entry, TEXT("frames"), 1.0));
					Animation.File = FPaths::GetCleanFilename(Text(**Entry, TEXT("file")));
					Animation.WeaponFile = FPaths::GetCleanFilename(Text(**Entry, TEXT("weapon_file")));
				}
			}
		}
	}
}

bool TriaxisArmorySend::Load(const FString& Dir, FTriaxisSend& Out, FString& OutError)
{
	using namespace TriaxisArmorySendLocals;
	Out = FTriaxisSend();
	Out.Dir = Dir;
	FString JsonText;
	const FString Path = FPaths::Combine(Dir, TEXT("scene.json"));
	if (!FFileHelper::LoadFileToString(JsonText, *Path))
	{
		OutError = FString::Printf(TEXT("cannot read %s"), *Path);
		return false;
	}
	const TSharedPtr<FJsonObject> Root = ReadJson(JsonText);
	if (!Root.IsValid() || Text(*Root, TEXT("format")) != TEXT("triaxis_armory_send"))
	{
		OutError = FString::Printf(TEXT("%s is not a TriaxisArmory send"), *Path);
		return false;
	}
	if (int32(Number(*Root, TEXT("version"), 0.0)) != 1)
	{
		OutError = TEXT("this send comes from a newer TriaxisArmory add-on: update the Unreal plugin");
		return false;
	}
	Out.Name = Text(*Root, TEXT("name"));
	Out.Folder = Text(*Root, TEXT("folder"));
	Out.bFirstPerson = Text(*Root, TEXT("view")) != TEXT("full_body");
	Out.FrameRate = FMath::Clamp(Number(*Root, TEXT("fps"), 30.0), 1.0, 1000.0);
	const TSharedPtr<FJsonObject>* CharacterObject = nullptr;
	if (Root->TryGetObjectField(TEXT("character"), CharacterObject))
	{
		FTriaxisSendCharacter Character;
		Character.Name = Text(**CharacterObject, TEXT("name"));
		Character.MeshFile = FPaths::GetCleanFilename(Text(**CharacterObject, TEXT("mesh_file")));
		Character.RigType = Text(**CharacterObject, TEXT("rig_type"));
		Character.HandRight = FName(*Text(**CharacterObject, TEXT("hand_r")));
		Character.HandLeft = FName(*Text(**CharacterObject, TEXT("hand_l")));
		Character.Head = FName(*Text(**CharacterObject, TEXT("head")));
		const TArray<TSharedPtr<FJsonValue>>* Materials = nullptr;
		if ((*CharacterObject)->TryGetArrayField(TEXT("materials"), Materials))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Materials)
			{
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				FTriaxisSendMaterial& Material = Character.Materials.AddDefaulted_GetRef();
				if (Value.IsValid() && Value->TryGetObject(Entry))
				{
					ReadMaterial(**Entry, Material);
				}
			}
		}
		Out.Character = MoveTemp(Character);
	}
	const TArray<TSharedPtr<FJsonValue>>* Weapons = nullptr;
	if (Root->TryGetArrayField(TEXT("weapons"), Weapons))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Weapons)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (Value.IsValid() && Value->TryGetObject(Entry))
			{
				ReadWeapon(**Entry, Out.Weapons.AddDefaulted_GetRef());
			}
		}
	}
	if (Out.Weapons.Num() == 0)
	{
		OutError = TEXT("the send has no weapon");
		return false;
	}
	return true;
}

bool TriaxisArmorySend::ReadAnimation(const FString& Path, FTriaxisAnimation& Out, FString& OutError)
{
	using namespace TriaxisArmorySendLocals;
	Out = FTriaxisAnimation();
	TArray64<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		OutError = FString::Printf(TEXT("cannot read %s"), *Path);
		return false;
	}
	uint32 Version = 0;
	uint32 HeaderBytes = 0;
	if (Bytes.Num() < 12 || FMemory::Memcmp(Bytes.GetData(), "CKAN", 4) != 0)
	{
		OutError = FString::Printf(TEXT("%s is not a .ckanim file"), *Path);
		return false;
	}
	FMemory::Memcpy(&Version, Bytes.GetData() + 4, 4);
	FMemory::Memcpy(&HeaderBytes, Bytes.GetData() + 8, 4);
	if (Version != 1 || int64(12) + HeaderBytes > Bytes.Num())
	{
		OutError = FString::Printf(TEXT("%s: version %u, or cut off"), *Path, Version);
		return false;
	}
	const FUTF8ToTCHAR HeaderText(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + 12), HeaderBytes);
	const TSharedPtr<FJsonObject> Header = ReadJson(FString(HeaderText.Length(), HeaderText.Get()));
	const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
	if (!Header.IsValid() || !Header->TryGetArrayField(TEXT("bones"), Names))
	{
		OutError = FString::Printf(TEXT("%s: unreadable header"), *Path);
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Name : *Names)
	{
		Out.Bones.Add(FName(*Name->AsString()));
	}
	Out.FrameRate = FMath::Clamp(Number(*Header, TEXT("fps"), 30.0), 1.0, 1000.0);
	Out.NumFrames = int32(Number(*Header, TEXT("frames"), 0.0));
	const int64 NumPlaces = int64(Out.NumFrames) * Out.Bones.Num();
	const int64 Start = 12 + int64(HeaderBytes);
	if (Out.NumFrames < 1 || Out.Bones.Num() == 0 || Bytes.Num() - Start != NumPlaces * 12 * int64(sizeof(float)))
	{
		OutError = FString::Printf(TEXT("%s: %d frames of %d bones do not match its size"), *Path, Out.NumFrames, Out.Bones.Num());
		return false;
	}
	Out.Places.Reserve(int32(NumPlaces));
	for (int64 Index = 0; Index < NumPlaces; ++Index)
	{
		float Values[12];
		FMemory::Memcpy(Values, Bytes.GetData() + Start + Index * sizeof(Values), sizeof(Values));
		double Matrix[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
		for (int32 Value = 0; Value < 12; ++Value)
		{
			if (!FMath::IsFinite(Values[Value]))
			{
				OutError = FString::Printf(TEXT("%s: a bone has no valid place"), *Path);
				return false;
			}
			Matrix[Value] = Values[Value];
		}
		// The weapon's own matrix has its own axes, not a bone's.
		const bool bWeapon = Out.Bones[int32(Index % Out.Bones.Num())] == WeaponBone;
		Out.Places.Add(bWeapon ? TriaxisArmoryMesh::TransformFromBlenderMatrix(Matrix) : TriaxisArmoryMesh::BoneTransformFromBlenderMatrix(Matrix));
	}
	return true;
}
