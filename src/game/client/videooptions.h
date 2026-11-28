#ifndef VIDEOOPTIONS_H
#define VIDEOOPTIONS_H

/* ==== CVIDEOOPTIONSMENU =============================================================================================================================== */
// CVideoOptionsMenu::Apply (client 0x4BC890, `48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 41 56 41 57`), the
// native behind the UI script's VideoOptions_Apply (registered at 0x35FFBA, thunk 0x35C8A0), queues
// "r_lod_switch_scale %g" with 0.6, 0.8 or 1.0 for the menu's model detail switch (+0x418, value at +0x46C) through
// IVEngineClient::ClientCmd_Unrestricted. This is the first instruction of that block; the block ends at 0x4BCA36.
// The 2015 client does the same (0x4473F6 to 0x447464).
inline CMemory g_pVideoOptionsApplyModelDetail;


#endif // VIDEOOPTIONS_H
