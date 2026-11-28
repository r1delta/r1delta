//=============================================================================//
//
// Purpose: Follows the Windows default playback device.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/icommandline.h"
#include "engine/cmd.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "engine/audio/sound_main_client.h"
#include "codecs/sound_cache.h"
#include "codecs/sound_device.h"

#include <mmdeviceapi.h>

//-----------------------------------------------------------------------------
// Purpose: HRESULT of the Windows default playback device query; XAudio2 2.4
//          device index 0 is that device. 0x80070490 = there is none.
//-----------------------------------------------------------------------------
static HRESULT SoundDevice_QueryDefault(IMMDeviceEnumerator* const pEnumerator)
{
	IMMDevice* pDevice = nullptr;
	const HRESULT hr = pEnumerator->GetDefaultAudioEndpoint(eRender, eConsole, &pDevice);

	if (pDevice)
		pDevice->Release();

	return hr;
}

//-----------------------------------------------------------------------------
// Purpose: S_Init (engine.dll+0x4A8A0) sets the 'unavailable' flag when it
//          cannot create the XAudio2 engine, the mastering voice or a voice
//          (no default playback device, for one) and never clears it; with
//          the flag set S_Shutdown does nothing and every play path returns
//          silent, so 'sound_reboot' recreated the device but stayed mute.
//          The failed S_Init released the engine object without clearing
//          the pointer (+0x4AD5F, +0x4FFF2 in the speaker-count restart),
//          which S_Shutdown would release again once the flag is clear.
//-----------------------------------------------------------------------------
void SoundDevice_ResetUnavailable()
{
	// '-nosound' sets the flag on purpose; S_Init sets it again.
	if (!*g_pbSoundUnavailable || CommandLine()->FindParm("-nosound"))
		return;

	*g_ppXAudio2 = nullptr;
	*g_pbSoundUnavailable = false;
	Msg(eDLL_T::AUDIO, "R1Delta audio: native audio was unavailable; retrying the output device\n");
}


static void Sound_RebootXAudio_f(const CCommand& /*args*/)
{
	Msg(eDLL_T::AUDIO, "Restarting XAudio...\n");
	Snd_Restart_f();
	Msg(eDLL_T::AUDIO, "Restarted XAudio...\n");
}

//-----------------------------------------------------------------------------
// Purpose: the endpoint notification sink. Windows calls it on its own
//          threads; the restart is queued for the main thread.
//-----------------------------------------------------------------------------
class CSoundDeviceNotifier final : public IMMNotificationClient
{
public:
	// One static instance; the reference count does not own it.
	virtual ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
	virtual ULONG STDMETHODCALLTYPE Release() override { return 1; }

	virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvInterface) override
	{
		if (!ppvInterface)
			return E_POINTER;

		if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient))
		{
			*ppvInterface = static_cast<IMMNotificationClient*>(this);
			return S_OK;
		}

		*ppvInterface = nullptr;
		return E_NOINTERFACE;
	}

	virtual HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR pwszDeviceId) override
	{
		if (flow == eRender && role == eMultimedia)
		{
			Msg(eDLL_T::AUDIO, "Default device changed to %ls\n", pwszDeviceId ? pwszDeviceId : L"(none)");
			Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "sound_reboot_xaudio\n");
		}

		return S_OK;
	}

	virtual HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR /*pwszDeviceId*/) override { return S_OK; }
	virtual HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR /*pwszDeviceId*/) override { return S_OK; }
	virtual HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR /*pwszDeviceId*/, DWORD /*dwNewState*/) override { return S_OK; }
	virtual HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR /*pwszDeviceId*/, const PROPERTYKEY /*key*/) override { return S_OK; }
};

static CSoundDeviceNotifier s_Notifier;
static IMMDeviceEnumerator* s_pDeviceEnumerator = nullptr;

//-----------------------------------------------------------------------------
// Purpose: after Host_Init, which ran S_Init on this thread (with COM
//          initialized for its XAudio2 engine)
//-----------------------------------------------------------------------------
static void SoundDevice_OnHostInit()
{
	new ConCommand("sound_reboot_xaudio", &Sound_RebootXAudio_f, "Restart native audio after changing the default output device.", FCVAR_NONE);

	// Without sound there is no device to follow.
	if (CommandLine()->FindParm("-nosound"))
		return;

	HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&s_pDeviceEnumerator));

	if (FAILED(hr))
	{
		s_pDeviceEnumerator = nullptr;
		Warning(eDLL_T::AUDIO, "R1Delta audio: device notification enumerator failed (0x%08lx)\n", static_cast<unsigned long>(hr));
		return;
	}

	// The engine prints nothing when S_Init fails. The notification is still
	// registered: a device that appears later restarts the sound system.
	if (*g_pbSoundUnavailable)
	{
		Warning(eDLL_T::AUDIO, "R1Delta audio: the engine could not open the output device (default playback device query 0x%08lx); sound is off until a default playback device appears or sound_reboot runs\n",
			static_cast<unsigned long>(SoundDevice_QueryDefault(s_pDeviceEnumerator)));
	}

	hr = s_pDeviceEnumerator->RegisterEndpointNotificationCallback(&s_Notifier);

	if (FAILED(hr))
	{
		s_pDeviceEnumerator->Release();
		s_pDeviceEnumerator = nullptr;
		Warning(eDLL_T::AUDIO, "R1Delta audio: device notification registration failed (0x%08lx)\n", static_cast<unsigned long>(hr));
	}
}

static void SoundDevice_OnHostShutdown()
{
	if (!s_pDeviceEnumerator)
		return;

	// Waits for a notification that is running.
	const HRESULT hr = s_pDeviceEnumerator->UnregisterEndpointNotificationCallback(&s_Notifier);

	if (FAILED(hr))
		Warning(eDLL_T::AUDIO, "R1Delta audio: device notification unregistration failed (0x%08lx)\n", static_cast<unsigned long>(hr));

	s_pDeviceEnumerator->Release();
	s_pDeviceEnumerator = nullptr;
}

void SoundDevice_Init()
{
	Host_AddInitCallback(&SoundDevice_OnHostInit);
	Host_AddShutdownCallback(&SoundDevice_OnHostShutdown);
}
