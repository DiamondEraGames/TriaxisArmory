// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryMeshFile.h"

#include "BoneWeights.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "ReferenceSkeleton.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SkeletalMeshAttributes.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"

namespace TriaxisArmoryMeshLocals
{
	constexpr uint8 Magic[4] = { 'C', 'K', 'B', 'M' };
	/** MAX_MESH_TEXTURE_COORDS_MD */
	constexpr int32 MaxUVChannels = 8;
	/** The Y flip of the Unreal <-> Blender mapping, per axis. */
	constexpr double AxisSign[3] = { 1.0, -1.0, 1.0 };

	template <typename T>
	bool CopyBlock(const uint8* Source, int64 Count, int32 ScalarsPerElement, TArray<T>& Out)
	{
		static_assert(sizeof(T) % 4 == 0, "4-byte scalars");
		if (ScalarsPerElement <= 0 || Count % ScalarsPerElement != 0 || Count / ScalarsPerElement > MAX_int32)
		{
			return false;
		}
		const int32 Num = static_cast<int32>(Count / ScalarsPerElement);
		Out.SetNumUninitialized(Num);
		for (int32 Index = 0; Index < Num; ++Index)
		{
			FMemory::Memcpy(reinterpret_cast<uint8*>(&Out[Index]), Source + int64(Index) * ScalarsPerElement * 4, ScalarsPerElement * 4);
		}
		return true;
	}

	void SerializeElements(FArchive& Ar, const void* Data, int64 NumElements, int32 ElementStride, int32 ScalarsPerElement)
	{
		const uint8* Bytes = static_cast<const uint8*>(Data);
		if (ElementStride == ScalarsPerElement * 4)
		{
			Ar.Serialize(const_cast<uint8*>(Bytes), NumElements * ElementStride);
			return;
		}
		for (int64 Index = 0; Index < NumElements; ++Index)
		{
			Ar.Serialize(const_cast<uint8*>(Bytes + Index * ElementStride), ScalarsPerElement * 4);
		}
	}

	void MultiplyRowMajor(const double A[16], const double B[16], double Out[16])
	{
		double Result[16];
		for (int32 Row = 0; Row < 4; ++Row)
		{
			for (int32 Col = 0; Col < 4; ++Col)
			{
				double Sum = 0.0;
				for (int32 K = 0; K < 4; ++K)
				{
					Sum += A[Row * 4 + K] * B[K * 4 + Col];
				}
				Result[Row * 4 + Col] = Sum;
			}
		}
		FMemory::Memcpy(Out, Result, sizeof(Result));
	}
}

bool FTriaxisMeshData::Validate(FString& OutError) const
{
	const int32 NumVertices = Positions.Num();
	const int32 NumCornersTotal = CornerVerts.Num();
	if (FaceSizes.Num() != FaceGroups.Num())
	{
		OutError = FString::Printf(TEXT("%d face sizes but %d face groups"), FaceSizes.Num(), FaceGroups.Num());
		return false;
	}
	int64 Sum = 0;
	for (int32 Face = 0; Face < FaceSizes.Num(); ++Face)
	{
		if (FaceSizes[Face] < 3)
		{
			OutError = FString::Printf(TEXT("face %d has %d corners"), Face, FaceSizes[Face]);
			return false;
		}
		if (!Groups.IsValidIndex(FaceGroups[Face]))
		{
			OutError = FString::Printf(TEXT("face %d uses group %d of %d"), Face, FaceGroups[Face], Groups.Num());
			return false;
		}
		Sum += FaceSizes[Face];
	}
	if (Sum != NumCornersTotal)
	{
		OutError = FString::Printf(TEXT("face sizes add up to %lld corners, the file has %d"), Sum, NumCornersTotal);
		return false;
	}
	for (int32 Corner = 0; Corner < NumCornersTotal; ++Corner)
	{
		if (CornerVerts[Corner] < 0 || CornerVerts[Corner] >= NumVertices)
		{
			OutError = FString::Printf(TEXT("corner %d uses vertex %d of %d"), Corner, CornerVerts[Corner], NumVertices);
			return false;
		}
	}
	if (Normals.Num() != NumCornersTotal)
	{
		OutError = FString::Printf(TEXT("%d normals for %d corners"), Normals.Num(), NumCornersTotal);
		return false;
	}
	for (int32 Channel = 0; Channel < UVs.Num(); ++Channel)
	{
		if (UVs[Channel].Num() != NumCornersTotal)
		{
			OutError = FString::Printf(TEXT("UV channel %d has %d values for %d corners"), Channel, UVs[Channel].Num(), NumCornersTotal);
			return false;
		}
	}
	if (Colors.Num() != 0 && Colors.Num() != NumCornersTotal)
	{
		OutError = FString::Printf(TEXT("%d colors for %d corners"), Colors.Num(), NumCornersTotal);
		return false;
	}
	for (const FIntPoint& Edge : HardEdges)
	{
		if (Edge.X < 0 || Edge.X >= NumVertices || Edge.Y < 0 || Edge.Y >= NumVertices)
		{
			OutError = FString::Printf(TEXT("hard edge (%d, %d) out of range"), Edge.X, Edge.Y);
			return false;
		}
	}
	if (FaceSizes.Num() > 0 && Groups.Num() == 0)
	{
		OutError = TEXT("faces but no material groups");
		return false;
	}
	for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
	{
		if (Bones[Bone].Parent >= Bone || Bones[Bone].Parent < INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("bone %d (%s) has parent %d: parents come first"), Bone, *Bones[Bone].Name, Bones[Bone].Parent);
			return false;
		}
	}
	if (SkinCounts.Num() > 0)
	{
		if (SkinCounts.Num() != NumVertices)
		{
			OutError = FString::Printf(TEXT("%d skin counts for %d vertices"), SkinCounts.Num(), NumVertices);
			return false;
		}
		int64 Influences = 0;
		for (const int32 Count : SkinCounts)
		{
			Influences += Count;
		}
		if (Influences != SkinBones.Num() || Influences != SkinWeights.Num())
		{
			OutError = FString::Printf(TEXT("skin blocks do not add up to %lld influences"), Influences);
			return false;
		}
		for (const int32 Bone : SkinBones)
		{
			if (!Bones.IsValidIndex(Bone))
			{
				OutError = FString::Printf(TEXT("an influence uses bone %d of %d"), Bone, Bones.Num());
				return false;
			}
		}
	}
	return true;
}

FVector3f TriaxisArmoryMesh::ToBlenderPoint(const FVector3f& P)
{
	return FVector3f(float(double(P.X) * BlenderPerUnreal), float(-double(P.Y) * BlenderPerUnreal), float(double(P.Z) * BlenderPerUnreal));
}

FVector3f TriaxisArmoryMesh::ToBlenderVector(const FVector3f& V)
{
	return FVector3f(V.X, -V.Y, V.Z);
}

FVector2f TriaxisArmoryMesh::ToBlenderUV(const FVector2f& UV)
{
	return FVector2f(UV.X, 1.0f - UV.Y);
}

void TriaxisArmoryMesh::TransformToBlenderMatrix(const FTransform& Transform, double OutRowMajor[16])
{
	using namespace TriaxisArmoryMeshLocals;
	// FMatrix is row-vector (p' = p * M): M.M[c][r] is row r, column c of the column-vector matrix Blender uses.
	// Blender's matrix is S * A * S^-1 with S = diag(0.01, -0.01, 0.01): the 0.01 cancels in the 3x3 part.
	const FMatrix M = Transform.ToMatrixWithScale();
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Col = 0; Col < 3; ++Col)
		{
			OutRowMajor[Row * 4 + Col] = AxisSign[Row] * AxisSign[Col] * M.M[Col][Row];
		}
		OutRowMajor[Row * 4 + 3] = AxisSign[Row] * M.M[3][Row] * BlenderPerUnreal;
	}
	OutRowMajor[12] = 0.0;
	OutRowMajor[13] = 0.0;
	OutRowMajor[14] = 0.0;
	OutRowMajor[15] = 1.0;
}

void TriaxisArmoryMesh::BoneTransformToBlenderMatrix(const FTransform& Transform, double OutRowMajor[16])
{
	using namespace TriaxisArmoryMeshLocals;
	// The mapped bone frame's columns are (X', -Y', Z'). Blender bones run along their own Y: bone Y = X' (Unreal's bone
	// X), bone Z = Z', bone X = Y' (a right-handed frame), i.e. the mapped matrix times a -90 degree turn about Z.
	FTransform NoScale = Transform;
	NoScale.SetScale3D(FVector::OneVector);
	double Mapped[16];
	TransformToBlenderMatrix(NoScale, Mapped);
	static const double TurnZ[16] = {
		0.0, 1.0, 0.0, 0.0,
		-1.0, 0.0, 0.0, 0.0,
		0.0, 0.0, 1.0, 0.0,
		0.0, 0.0, 0.0, 1.0 };
	MultiplyRowMajor(Mapped, TurnZ, OutRowMajor);
}

FTransform TriaxisArmoryMesh::TransformFromBlenderMatrix(const double RowMajor[16])
{
	using namespace TriaxisArmoryMeshLocals;
	FMatrix M = FMatrix::Identity;
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Col = 0; Col < 3; ++Col)
		{
			M.M[Col][Row] = AxisSign[Row] * AxisSign[Col] * RowMajor[Row * 4 + Col];
		}
		M.M[3][Row] = AxisSign[Row] * RowMajor[Row * 4 + 3] / BlenderPerUnreal;
	}
	return FTransform(M);
}

FTransform TriaxisArmoryMesh::BoneTransformFromBlenderMatrix(const double RowMajor[16])
{
	using namespace TriaxisArmoryMeshLocals;
	static const double TurnBack[16] = {
		0.0, -1.0, 0.0, 0.0,
		1.0, 0.0, 0.0, 0.0,
		0.0, 0.0, 1.0, 0.0,
		0.0, 0.0, 0.0, 1.0 };
	double Mapped[16];
	MultiplyRowMajor(RowMajor, TurnBack, Mapped);
	return TransformFromBlenderMatrix(Mapped);
}

void TriaxisArmoryMesh::ToMeshDescription(const FTriaxisMeshData& Data, FMeshDescription& OutMeshDescription)
{
	using namespace UE::AnimationCore;
	FSkeletalMeshAttributes Attributes(OutMeshDescription);
	Attributes.Register();
	const int32 NumChannels = FMath::Clamp(Data.UVs.Num(), 1, TriaxisArmoryMeshLocals::MaxUVChannels);
	TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
	UVs.SetNumChannels(NumChannels);
	OutMeshDescription.SetNumUVChannels(NumChannels);
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
	TPolygonGroupAttributesRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
	FSkinWeightsVertexAttributesRef Weights = Attributes.GetVertexSkinWeights();

	const float UnrealPerBlender = float(1.0 / BlenderPerUnreal);
	OutMeshDescription.ReserveNewVertices(Data.Positions.Num());
	OutMeshDescription.ReserveNewVertexInstances(Data.CornerVerts.Num());
	OutMeshDescription.ReserveNewPolygons(Data.FaceSizes.Num());
	int32 Influence = 0;
	TArray<FBoneWeight> VertexWeights;
	for (int32 Index = 0; Index < Data.Positions.Num(); ++Index)
	{
		const FVertexID Vertex = OutMeshDescription.CreateVertex();
		const FVector3f& P = Data.Positions[Index];
		Positions[Vertex] = FVector3f(P.X, -P.Y, P.Z) * UnrealPerBlender;
		if (Data.IsSkinned())
		{
			VertexWeights.Reset();
			for (int32 Count = 0; Count < Data.SkinCounts[Index]; ++Count, ++Influence)
			{
				VertexWeights.Add(FBoneWeight(FBoneIndexType(Data.SkinBones[Influence]), Data.SkinWeights[Influence]));
			}
			Weights.Set(Vertex, VertexWeights);
		}
	}
	TArray<FPolygonGroupID> Groups;
	for (const FTriaxisMeshGroup& Group : Data.Groups)
	{
		const FPolygonGroupID GroupID = OutMeshDescription.CreatePolygonGroup();
		SlotNames[GroupID] = Group.SlotName;
		Groups.Add(GroupID);
	}
	int32 Corner = 0;
	TArray<FVertexInstanceID> Instances;
	for (int32 Face = 0; Face < Data.FaceSizes.Num(); ++Face)
	{
		Instances.Reset();
		TSet<int32, DefaultKeyFuncs<int32>, TInlineSetAllocator<8>> Used;
		bool bRepeats = false;
		for (int32 Count = 0; Count < Data.FaceSizes[Face]; ++Count, ++Corner)
		{
			bool bAlready = false;
			Used.Add(Data.CornerVerts[Corner], &bAlready);
			bRepeats |= bAlready;
			const FVertexInstanceID Instance = OutMeshDescription.CreateVertexInstance(FVertexID(Data.CornerVerts[Corner]));
			const FVector3f& N = Data.Normals[Corner];
			Normals[Instance] = FVector3f(N.X, -N.Y, N.Z);
			for (int32 Channel = 0; Channel < Data.UVs.Num() && Channel < NumChannels; ++Channel)
			{
				const FVector2f& UV = Data.UVs[Channel][Corner];
				UVs.Set(Instance, Channel, FVector2f(UV.X, 1.0f - UV.Y));
			}
			Colors[Instance] = Data.Colors.Num() > 0 ? Data.Colors[Corner] : FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
			Instances.Add(Instance);
		}
		if (!bRepeats)
		{
			OutMeshDescription.CreatePolygon(Groups[Data.FaceGroups[Face]], Instances);
		}
	}
	for (const FIntPoint& Edge : Data.HardEdges)
	{
		const FEdgeID EdgeID = OutMeshDescription.GetVertexPairEdge(FVertexID(Edge.X), FVertexID(Edge.Y));
		if (EdgeID != FEdgeID(INDEX_NONE))
		{
			Attributes.GetEdgeHardnesses()[EdgeID] = true;
		}
	}
}

TArray<FTransform> TriaxisArmoryMesh::ComponentSpaceRefPose(const FReferenceSkeleton& Skeleton)
{
	const TArray<FTransform>& Local = Skeleton.GetRawRefBonePose();
	TArray<FTransform> Global;
	Global.SetNum(Local.Num());
	for (int32 Bone = 0; Bone < Local.Num(); ++Bone)
	{
		const int32 Parent = Skeleton.GetRawParentIndex(Bone);
		Global[Bone] = Global.IsValidIndex(Parent) && Parent < Bone ? Local[Bone] * Global[Parent] : Local[Bone];
	}
	return Global;
}

bool TriaxisArmoryMesh::Write(const FString& Path, const FTriaxisMeshData& Data, FString& OutError)
{
	using namespace TriaxisArmoryMeshLocals;
	if (!Data.Validate(OutError))
	{
		return false;
	}

	struct FPlannedBlock
	{
		FString Name;
		const void* Data;
		int64 NumElements;
		int32 Stride;
		int32 Scalars;
		bool bFloat;
	};
	TArray<FPlannedBlock> Blocks;
	Blocks.Add({ TEXT("positions"), Data.Positions.GetData(), Data.Positions.Num(), int32(sizeof(FVector3f)), 3, true });
	Blocks.Add({ TEXT("face_sizes"), Data.FaceSizes.GetData(), Data.FaceSizes.Num(), int32(sizeof(int32)), 1, false });
	Blocks.Add({ TEXT("corner_verts"), Data.CornerVerts.GetData(), Data.CornerVerts.Num(), int32(sizeof(int32)), 1, false });
	Blocks.Add({ TEXT("face_groups"), Data.FaceGroups.GetData(), Data.FaceGroups.Num(), int32(sizeof(int32)), 1, false });
	Blocks.Add({ TEXT("normals"), Data.Normals.GetData(), Data.Normals.Num(), int32(sizeof(FVector3f)), 3, true });
	for (int32 Channel = 0; Channel < Data.UVs.Num(); ++Channel)
	{
		Blocks.Add({ FString::Printf(TEXT("uv%d"), Channel), Data.UVs[Channel].GetData(), Data.UVs[Channel].Num(), int32(sizeof(FVector2f)), 2, true });
	}
	if (Data.Colors.Num() > 0)
	{
		Blocks.Add({ TEXT("colors"), Data.Colors.GetData(), Data.Colors.Num(), int32(sizeof(FVector4f)), 4, true });
	}
	if (Data.HardEdges.Num() > 0)
	{
		Blocks.Add({ TEXT("hard_edges"), Data.HardEdges.GetData(), Data.HardEdges.Num(), int32(sizeof(FIntPoint)), 2, false });
	}
	const bool bSkinned = Data.IsSkinned();
	if (bSkinned)
	{
		Blocks.Add({ TEXT("skin_counts"), Data.SkinCounts.GetData(), Data.SkinCounts.Num(), int32(sizeof(int32)), 1, false });
		Blocks.Add({ TEXT("skin_bones"), Data.SkinBones.GetData(), Data.SkinBones.Num(), int32(sizeof(int32)), 1, false });
		Blocks.Add({ TEXT("skin_weights"), Data.SkinWeights.GetData(), Data.SkinWeights.Num(), int32(sizeof(float)), 1, true });
	}
	const uint32 Version = bSkinned ? 2 : 1;

	TSharedRef<FJsonObject> Header = MakeShared<FJsonObject>();
	Header->SetStringField(TEXT("format"), TEXT("ckmesh"));
	Header->SetNumberField(TEXT("version"), Version);
	Header->SetStringField(TEXT("space"), TEXT("blender"));
	Header->SetStringField(TEXT("units"), TEXT("m"));
	Header->SetNumberField(TEXT("vertices"), Data.Positions.Num());
	Header->SetNumberField(TEXT("faces"), Data.FaceSizes.Num());
	Header->SetNumberField(TEXT("corners"), Data.CornerVerts.Num());
	Header->SetNumberField(TEXT("uv_channels"), Data.UVs.Num());
	Header->SetBoolField(TEXT("has_colors"), Data.Colors.Num() > 0);
	Header->SetNumberField(TEXT("dropped_faces"), Data.DroppedFaces);
	TArray<TSharedPtr<FJsonValue>> GroupValues;
	for (const FTriaxisMeshGroup& Group : Data.Groups)
	{
		TSharedRef<FJsonObject> GroupObject = MakeShared<FJsonObject>();
		GroupObject->SetStringField(TEXT("slot"), Group.SlotName.ToString());
		GroupObject->SetStringField(TEXT("material"), Group.MaterialPath);
		GroupObject->SetNumberField(TEXT("source"), Group.SourceGroup);
		GroupValues.Add(MakeShared<FJsonValueObject>(GroupObject));
	}
	Header->SetArrayField(TEXT("groups"), GroupValues);
	if (Data.Bones.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> BoneValues;
		for (const FTriaxisMeshBone& Bone : Data.Bones)
		{
			TSharedRef<FJsonObject> BoneObject = MakeShared<FJsonObject>();
			BoneObject->SetStringField(TEXT("name"), Bone.Name);
			BoneObject->SetNumberField(TEXT("parent"), Bone.Parent);
			TArray<TSharedPtr<FJsonValue>> MatrixValues;
			for (int32 Index = 0; Index < 16; ++Index)
			{
				MatrixValues.Add(MakeShared<FJsonValueNumber>(Bone.Matrix[Index]));
			}
			BoneObject->SetArrayField(TEXT("matrix"), MatrixValues);
			BoneValues.Add(MakeShared<FJsonValueObject>(BoneObject));
		}
		Header->SetArrayField(TEXT("bones"), BoneValues);
	}
	TArray<TSharedPtr<FJsonValue>> BlockValues;
	for (const FPlannedBlock& Block : Blocks)
	{
		TSharedRef<FJsonObject> BlockObject = MakeShared<FJsonObject>();
		BlockObject->SetStringField(TEXT("name"), Block.Name);
		BlockObject->SetStringField(TEXT("type"), Block.bFloat ? TEXT("f32") : TEXT("i32"));
		BlockObject->SetNumberField(TEXT("count"), double(Block.NumElements * Block.Scalars));
		BlockValues.Add(MakeShared<FJsonValueObject>(BlockObject));
	}
	Header->SetArrayField(TEXT("blocks"), BlockValues);

	FString HeaderText;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&HeaderText);
	if (!FJsonSerializer::Serialize(Header, Writer))
	{
		OutError = TEXT("could not write the header");
		return false;
	}
	FTCHARToUTF8 HeaderUtf8(*HeaderText);

	const FString TempPath = Path + TEXT(".tmp");
	{
		TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileWriter(*TempPath));
		if (!Ar)
		{
			OutError = FString::Printf(TEXT("cannot write %s"), *TempPath);
			return false;
		}
		Ar->Serialize(const_cast<uint8*>(Magic), 4);
		uint32 FileVersion = Version;
		*Ar << FileVersion;
		uint32 HeaderBytes = uint32(HeaderUtf8.Length());
		*Ar << HeaderBytes;
		Ar->Serialize(const_cast<ANSICHAR*>(HeaderUtf8.Get()), HeaderBytes);
		for (const FPlannedBlock& Block : Blocks)
		{
			SerializeElements(*Ar, Block.Data, Block.NumElements, Block.Stride, Block.Scalars);
		}
		const bool bError = Ar->IsError();
		Ar->Close();
		if (bError)
		{
			OutError = FString::Printf(TEXT("write error in %s"), *TempPath);
			IFileManager::Get().Delete(*TempPath);
			return false;
		}
	}
	if (!IFileManager::Get().Move(*Path, *TempPath, true, true))
	{
		OutError = FString::Printf(TEXT("cannot rename %s"), *TempPath);
		return false;
	}
	return true;
}

bool TriaxisArmoryMesh::Read(const FString& Path, FTriaxisMeshData& OutData, FString& OutError)
{
	using namespace TriaxisArmoryMeshLocals;
	OutData = FTriaxisMeshData();
	TArray64<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		OutError = FString::Printf(TEXT("cannot read %s"), *Path);
		return false;
	}
	if (Bytes.Num() < 12 || FMemory::Memcmp(Bytes.GetData(), Magic, 4) != 0)
	{
		OutError = FString::Printf(TEXT("%s is not a .ckmesh file"), *Path);
		return false;
	}
	uint32 Version = 0;
	uint32 HeaderBytes = 0;
	FMemory::Memcpy(&Version, Bytes.GetData() + 4, 4);
	FMemory::Memcpy(&HeaderBytes, Bytes.GetData() + 8, 4);
	if (Version != 1 && Version != 2)
	{
		OutError = FString::Printf(TEXT("%s: version %u"), *Path, Version);
		return false;
	}
	if (int64(12) + HeaderBytes > Bytes.Num())
	{
		OutError = FString::Printf(TEXT("%s: header runs past the end"), *Path);
		return false;
	}
	const FUTF8ToTCHAR HeaderText(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + 12), HeaderBytes);
	TSharedPtr<FJsonObject> Header;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(FString(HeaderText.Length(), HeaderText.Get()));
	if (!FJsonSerializer::Deserialize(Reader, Header) || !Header.IsValid())
	{
		OutError = FString::Printf(TEXT("%s: unreadable header"), *Path);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* GroupValues = nullptr;
	if (Header->TryGetArrayField(TEXT("groups"), GroupValues))
	{
		for (const TSharedPtr<FJsonValue>& Value : *GroupValues)
		{
			const TSharedPtr<FJsonObject> GroupObject = Value.IsValid() ? Value->AsObject() : nullptr;
			if (GroupObject.IsValid())
			{
				FTriaxisMeshGroup& Group = OutData.Groups.AddDefaulted_GetRef();
				Group.SlotName = FName(*GroupObject->GetStringField(TEXT("slot")));
				GroupObject->TryGetStringField(TEXT("material"), Group.MaterialPath);
				GroupObject->TryGetNumberField(TEXT("source"), Group.SourceGroup);
			}
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* BoneValues = nullptr;
	if (Header->TryGetArrayField(TEXT("bones"), BoneValues))
	{
		for (const TSharedPtr<FJsonValue>& Value : *BoneValues)
		{
			const TSharedPtr<FJsonObject> BoneObject = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!BoneObject.IsValid())
			{
				continue;
			}
			FTriaxisMeshBone& Bone = OutData.Bones.AddDefaulted_GetRef();
			Bone.Name = BoneObject->GetStringField(TEXT("name"));
			BoneObject->TryGetNumberField(TEXT("parent"), Bone.Parent);
			const TArray<TSharedPtr<FJsonValue>>* MatrixValues = nullptr;
			if (BoneObject->TryGetArrayField(TEXT("matrix"), MatrixValues) && MatrixValues->Num() == 16)
			{
				for (int32 Index = 0; Index < 16; ++Index)
				{
					Bone.Matrix[Index] = (*MatrixValues)[Index]->AsNumber();
				}
			}
		}
	}
	Header->TryGetNumberField(TEXT("dropped_faces"), OutData.DroppedFaces);

	const TArray<TSharedPtr<FJsonValue>>* BlockValues = nullptr;
	if (!Header->TryGetArrayField(TEXT("blocks"), BlockValues))
	{
		OutError = FString::Printf(TEXT("%s: no blocks"), *Path);
		return false;
	}
	int64 Offset = 12 + int64(HeaderBytes);
	for (const TSharedPtr<FJsonValue>& Value : *BlockValues)
	{
		const TSharedPtr<FJsonObject> BlockObject = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!BlockObject.IsValid())
		{
			OutError = FString::Printf(TEXT("%s: bad block entry"), *Path);
			return false;
		}
		const FString Name = BlockObject->GetStringField(TEXT("name"));
		const int64 Count = int64(BlockObject->GetNumberField(TEXT("count")));
		if (Count < 0 || Offset + Count * 4 > Bytes.Num())
		{
			OutError = FString::Printf(TEXT("%s: block %s runs past the end"), *Path, *Name);
			return false;
		}
		const uint8* Source = Bytes.GetData() + Offset;
		bool bOk = true;
		if (Name == TEXT("positions")) { bOk = CopyBlock(Source, Count, 3, OutData.Positions); }
		else if (Name == TEXT("face_sizes")) { bOk = CopyBlock(Source, Count, 1, OutData.FaceSizes); }
		else if (Name == TEXT("corner_verts")) { bOk = CopyBlock(Source, Count, 1, OutData.CornerVerts); }
		else if (Name == TEXT("face_groups")) { bOk = CopyBlock(Source, Count, 1, OutData.FaceGroups); }
		else if (Name == TEXT("normals")) { bOk = CopyBlock(Source, Count, 3, OutData.Normals); }
		else if (Name.StartsWith(TEXT("uv")) && Name.Len() > 2 && FChar::IsDigit(Name[2]))
		{
			const int32 Channel = FCString::Atoi(*Name.Mid(2));
			if (Channel < 0 || Channel >= MaxUVChannels)
			{
				OutError = FString::Printf(TEXT("%s: UV channel %d"), *Path, Channel);
				return false;
			}
			if (OutData.UVs.Num() <= Channel)
			{
				OutData.UVs.SetNum(Channel + 1);
			}
			bOk = CopyBlock(Source, Count, 2, OutData.UVs[Channel]);
		}
		else if (Name == TEXT("colors")) { bOk = CopyBlock(Source, Count, 4, OutData.Colors); }
		else if (Name == TEXT("hard_edges")) { bOk = CopyBlock(Source, Count, 2, OutData.HardEdges); }
		else if (Name == TEXT("skin_counts")) { bOk = CopyBlock(Source, Count, 1, OutData.SkinCounts); }
		else if (Name == TEXT("skin_bones")) { bOk = CopyBlock(Source, Count, 1, OutData.SkinBones); }
		else if (Name == TEXT("skin_weights")) { bOk = CopyBlock(Source, Count, 1, OutData.SkinWeights); }
		if (!bOk)
		{
			OutError = FString::Printf(TEXT("%s: block %s has %lld values"), *Path, *Name, Count);
			return false;
		}
		Offset += Count * 4;
	}
	return OutData.Validate(OutError);
}

void TriaxisArmoryMesh::FromMeshDescription(const FMeshDescription& MeshDescription, FTriaxisMeshData& OutData, TArray<int32>* OutVertexIndex)
{
	using namespace TriaxisArmoryMeshLocals;
	OutData = FTriaxisMeshData();
	FStaticMeshConstAttributes Attributes(MeshDescription);
	const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
	const TVertexInstanceAttributesConstRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	const TVertexInstanceAttributesConstRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
	const TVertexInstanceAttributesConstRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
	const TEdgeAttributesConstRef<bool> Hard = Attributes.GetEdgeHardnesses();
	const TPolygonGroupAttributesConstRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();

	const int32 NumUV = UVs.IsValid() ? FMath::Min(UVs.GetNumChannels(), MaxUVChannels) : 0;
	const bool bColors = Colors.IsValid() && FStaticMeshOperations::HasVertexColor(MeshDescription);

	// Groups in element order: the order the mesh builders make sections in, so group i is section i.
	TArray<int32> GroupOrdinal;
	GroupOrdinal.Init(INDEX_NONE, MeshDescription.PolygonGroups().GetArraySize());
	for (const FPolygonGroupID GroupID : MeshDescription.PolygonGroups().GetElementIDs())
	{
		GroupOrdinal[GroupID.GetValue()] = OutData.Groups.Num();
		FTriaxisMeshGroup& Group = OutData.Groups.AddDefaulted_GetRef();
		Group.SlotName = SlotNames.IsValid() ? SlotNames[GroupID] : NAME_None;
		Group.SourceGroup = OutData.Groups.Num() - 1;
	}

	TArray<int32> VertexIndex;
	VertexIndex.Init(INDEX_NONE, MeshDescription.Vertices().GetArraySize());
	const int32 NumInstances = MeshDescription.VertexInstances().Num();
	OutData.Normals.Reserve(NumInstances);
	OutData.CornerVerts.Reserve(NumInstances);
	OutData.UVs.SetNum(NumUV);
	for (TArray<FVector2f>& Channel : OutData.UVs)
	{
		Channel.Reserve(NumInstances);
	}
	if (bColors)
	{
		OutData.Colors.Reserve(NumInstances);
	}
	OutData.FaceSizes.Reserve(MeshDescription.Polygons().Num());
	OutData.FaceGroups.Reserve(MeshDescription.Polygons().Num());

	TArray<FVertexInstanceID> Corners;
	for (const FPolygonID PolygonID : MeshDescription.Polygons().GetElementIDs())
	{
		Corners.Reset();
		MeshDescription.GetPolygonVertexInstances(PolygonID, Corners);
		bool bDegenerate = Corners.Num() < 3;
		for (int32 First = 0; First < Corners.Num() && !bDegenerate; ++First)
		{
			for (int32 Second = First + 1; Second < Corners.Num(); ++Second)
			{
				if (MeshDescription.GetVertexInstanceVertex(Corners[First]) == MeshDescription.GetVertexInstanceVertex(Corners[Second]))
				{
					bDegenerate = true;
					break;
				}
			}
		}
		if (bDegenerate)
		{
			++OutData.DroppedFaces;
			continue;
		}
		OutData.FaceSizes.Add(Corners.Num());
		OutData.FaceGroups.Add(GroupOrdinal[MeshDescription.GetPolygonPolygonGroup(PolygonID).GetValue()]);
		for (const FVertexInstanceID InstanceID : Corners)
		{
			const FVertexID VertexID = MeshDescription.GetVertexInstanceVertex(InstanceID);
			int32& Index = VertexIndex[VertexID.GetValue()];
			if (Index == INDEX_NONE)
			{
				Index = OutData.Positions.Add(ToBlenderPoint(Positions[VertexID]));
			}
			OutData.CornerVerts.Add(Index);
			const FVector3f Normal = Normals.IsValid() ? Normals[InstanceID].GetSafeNormal() : FVector3f::ZeroVector;
			OutData.Normals.Add(ToBlenderVector(Normal));
			for (int32 Channel = 0; Channel < NumUV; ++Channel)
			{
				OutData.UVs[Channel].Add(ToBlenderUV(UVs.Get(InstanceID, Channel)));
			}
			if (bColors)
			{
				OutData.Colors.Add(Colors[InstanceID]);
			}
		}
	}

	if (Hard.IsValid())
	{
		for (const FEdgeID EdgeID : MeshDescription.Edges().GetElementIDs())
		{
			if (!Hard[EdgeID])
			{
				continue;
			}
			const int32 First = VertexIndex[MeshDescription.GetEdgeVertex(EdgeID, 0).GetValue()];
			const int32 Second = VertexIndex[MeshDescription.GetEdgeVertex(EdgeID, 1).GetValue()];
			if (First != INDEX_NONE && Second != INDEX_NONE)
			{
				OutData.HardEdges.Add(FIntPoint(First, Second));
			}
		}
	}
	if (OutVertexIndex)
	{
		*OutVertexIndex = MoveTemp(VertexIndex);
	}
}

void TriaxisArmoryMesh::AddSkin(const FMeshDescription& MeshDescription, const FReferenceSkeleton& Skeleton, const TArray<int32>& VertexIndex, FTriaxisMeshData& Data)
{
	const int32 NumBones = Skeleton.GetRawBoneNum();
	const TArray<FTransform> Global = ComponentSpaceRefPose(Skeleton);
	Data.Bones.Reset(NumBones);
	for (int32 Bone = 0; Bone < NumBones; ++Bone)
	{
		FTriaxisMeshBone& Out = Data.Bones.AddDefaulted_GetRef();
		Out.Name = Skeleton.GetRawRefBoneInfo()[Bone].Name.ToString();
		Out.Parent = Skeleton.GetRawParentIndex(Bone);
		BoneTransformToBlenderMatrix(Global[Bone], Out.Matrix);
	}

	FSkeletalMeshConstAttributes Attributes(MeshDescription);
	const FSkinWeightsVertexAttributesConstRef Weights = Attributes.GetVertexSkinWeights();
	Data.SkinCounts.Init(0, Data.Positions.Num());
	Data.SkinBones.Reset();
	Data.SkinWeights.Reset();
	if (!Weights.IsValid() || NumBones == 0)
	{
		// No weights: every vertex follows the root bone.
		if (NumBones > 0)
		{
			for (int32& Count : Data.SkinCounts)
			{
				Count = 1;
				Data.SkinBones.Add(0);
				Data.SkinWeights.Add(1.0f);
			}
		}
		return;
	}
	// Positions are in output order: walk the vertex IDs in that order.
	TArray<FVertexID> VertexOfIndex;
	VertexOfIndex.Init(FVertexID(INDEX_NONE), Data.Positions.Num());
	for (int32 VertexID = 0; VertexID < VertexIndex.Num(); ++VertexID)
	{
		const int32 Index = VertexIndex[VertexID];
		if (Index != INDEX_NONE)
		{
			VertexOfIndex[Index] = FVertexID(VertexID);
		}
	}
	for (int32 Index = 0; Index < VertexOfIndex.Num(); ++Index)
	{
		const FVertexBoneWeightsConst BoneWeights = Weights.Get(VertexOfIndex[Index]);
		int32 Count = 0;
		for (int32 Influence = 0; Influence < BoneWeights.Num(); ++Influence)
		{
			const UE::AnimationCore::FBoneWeight Weight = BoneWeights[Influence];
			const int32 Bone = Weight.GetBoneIndex();
			const float Value = Weight.GetWeight();
			if (Bone < 0 || Bone >= NumBones || Value <= 0.0f)
			{
				continue;
			}
			Data.SkinBones.Add(Bone);
			Data.SkinWeights.Add(Value);
			++Count;
		}
		if (Count == 0)
		{
			Data.SkinBones.Add(0);
			Data.SkinWeights.Add(1.0f);
			Count = 1;
		}
		Data.SkinCounts[Index] = Count;
	}
}
