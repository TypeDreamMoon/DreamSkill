// Copyright DreamMoon. All Rights Reserved.

#include "MCP/DreamSkillMCP.h"

#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "IPAddress.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace UE::DreamSkill::Editor::MCP
{
	bool Enabled(const TCHAR* Options)
	{
		return FParse::Param(Options, TEXT("DreamSkillMCP")) && !FParse::Param(Options, TEXT("NoDreamMCP"))
			&& !FParse::Param(Options, TEXT("DreamMCPHost")) && !FParse::Param(Options, TEXT("unattended"))
			&& !FCString::Strifind(Options, TEXT("-ExecCmds=")) && !FCString::Strifind(Options, TEXT("-run="));
	}

	struct FConnection
	{
		FSocket* Socket = nullptr;
		double Deadline = 0;
		TArray<uint8> Input, Output;
		int32 Sent = 0;

		bool Pump(const FString& Token)
		{
			if (FPlatformTime::Seconds() >= Deadline) { return false; }
			if (Output.IsEmpty())
			{
				uint8 Chunk[4096];
				int32 Count = 0;
				if (!Socket->Recv(Chunk, UE_ARRAY_COUNT(Chunk), Count)) { return false; }
				if (Count <= 0) { return true; }
				Input.Append(Chunk, Count);
				if (!Respond(Input, Token, ReadSource, Output)) { return true; }
			}
			int32 Count = 0;
			if (!Socket->Send(Output.GetData() + Sent, Output.Num() - Sent, Count))
			{
				return ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLastErrorCode() == SE_EWOULDBLOCK;
			}
			Sent += Count;
			return Sent < Output.Num();
		}
	};

	class FLocalService
	{
	public:
		explicit FLocalService(ISocketSubsystem& InSockets) : Sockets(InSockets) {}

		~FLocalService()
		{
			if (Ticker.IsValid()) { FTSTicker::GetCoreTicker().RemoveTicker(Ticker); }
			for (auto& Client : Clients) { Sockets.DestroySocket(Client.Socket); }
			if (Listener) { Sockets.DestroySocket(Listener); }
			// A newer process may own the rendezvous file by the time the editor closes.
			FString Text;
			if (!Discovery.IsEmpty() && SafeDiscovery(Discovery) && FFileHelper::LoadFileToString(Text, *Discovery)
				&& Text == Published) { IFileManager::Get().Delete(*Discovery); }
		}

		bool Start()
		{
			Listener = Sockets.CreateSocket(NAME_Stream, TEXT("DreamSkillMCP"), FNetworkProtocolTypes::IPv4);
			auto Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
			Address->SetLoopbackAddress();
			Address->SetPort(0);
			if (!Listener || Address->ToString(false) != TEXT("127.0.0.1") || !Listener->SetNonBlocking()
				|| !Listener->Bind(*Address) || !Listener->Listen(8)) { return false; }
			Listener->GetAddress(*Address);
			if (Address->ToString(false) != TEXT("127.0.0.1") || Address->GetPort() <= 0) { return false; }
			Token = FGuid::NewGuid().ToString(EGuidFormats::Digits) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FLocalService::Tick));
			return Publish(Address->GetPort());
		}

	private:
		ISocketSubsystem& Sockets;
		FSocket* Listener = nullptr;
		TArray<FConnection> Clients;
		FTSTicker::FDelegateHandle Ticker;
		FString Discovery, Published, Token;

		bool Tick(float)
		{
			bool bPending = false;
			if (Clients.Num() < 8 && Listener->HasPendingConnection(bPending) && bPending)
			{
				auto Peer = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
				if (FSocket* Socket = Listener->Accept(*Peer, TEXT("DreamSkillMCPClient")))
				{
					if (Peer->ToString(false) == TEXT("127.0.0.1") && Socket->SetNonBlocking())
					{
						auto& Client = Clients.AddDefaulted_GetRef();
						Client.Socket = Socket;
						Client.Deadline = FPlatformTime::Seconds() + 10.0;
					}
					else { Sockets.DestroySocket(Socket); }
				}
			}
			for (int32 I = Clients.Num() - 1; I >= 0; --I)
			{
				if (!Clients[I].Pump(Token))
				{
					Sockets.DestroySocket(Clients[I].Socket);
					Clients.RemoveAtSwap(I);
				}
			}
			return true;
		}

		static bool SafeDiscovery(const FString& Path)
		{
			auto& Files = FPlatformFileManager::Get().GetPlatformFile();
			const FString Folder = FPaths::GetPath(Path);
			return Files.IsSymlink(*Path) == ESymlinkResult::NonSymlink && Files.IsSymlink(*Folder) == ESymlinkResult::NonSymlink
				&& Files.IsSymlink(*FPaths::GetPath(Folder)) == ESymlinkResult::NonSymlink;
		}

		bool Publish(int32 Port)
		{
			auto& Files = IFileManager::Get();
			const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DreamMCP"));
			const FString Path = Folder / TEXT("skill.json");
			if (!SafeDiscovery(Path) || !Files.MakeDirectory(*Folder, true)) { return false; }
			if (Files.FileExists(*Path))
			{
				FString Text;
				if (Files.FileSize(*Path) > 8192 || !FFileHelper::LoadFileToString(Text, *Path)) { return false; }
				auto Owner = Decode(Text);
				uint32 Pid = 0;
				if (!Owner || Owner->GetStringField(TEXT("id")) != TEXT("skill") || !Owner->TryGetNumberField(TEXT("pid"), Pid)
					|| !Pid || FPlatformProcess::IsApplicationRunning(Pid)) { return false; }
			}
			auto Record = Identity();
			Record->SetNumberField(TEXT("port"), Port);
			Record->SetStringField(TEXT("route"), TEXT("/dream/skill"));
			Record->SetStringField(TEXT("startedAt"), FDateTime::UtcNow().ToIso8601());
			Record->SetStringField(TEXT("token"), Token);
			Published = Encode(Record);
			const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
			if (!FFileHelper::SaveStringToFile(Published, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
				|| !Files.Move(*Path, *Temp, true))
			{
				Files.Delete(*Temp);
				return false;
			}
			Discovery = Path;
			return true;
		}
	};

	static TUniquePtr<FLocalService> Service;

	void Startup()
	{
		if (Service || !GIsEditor || IsRunningCommandlet() || !Enabled(FCommandLine::Get())) { return; }
		auto* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (Sockets && ValidManifest())
		{
			Service = MakeUnique<FLocalService>(*Sockets);
			if (Service->Start()) { return; }
			Service.Reset();
		}
		UE_LOG(LogTemp, Warning, TEXT("DreamSkill MCP disabled: check the manifest, loopback socket and discovery file ownership."));
	}

	void Shutdown()
	{
		Service.Reset();
	}
}
