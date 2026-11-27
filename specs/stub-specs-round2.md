# Stub specs, round 2: exports no game of ours imports

Written 2026-11-26 by stub-noref-research. Round 1 (the 191 imported functions) is in specs/stub-specs.md.
This file is the same text that was handed to each stub-backfill stream, grouped by owner. Origin tags and the sources rule are explained at the top of specs/stub-specs.md.

Rule of thumb used for every "left" or failure row: return a value that fails for every caller convention, so no caller reads outputs we never wrote. Negative HRESULT (0x80004005) or negative NTSTATUS (0xC0000001 / 0xC000009D) does that; 0x65B and 0x32 only fail for Win32-error callers.

sources: xenia-canary 2da2519 (credited, code portable), Microsoft public docs for Win32/NT/WinHTTP/Winsock shapes, FIPS 180-4 and NIST SP 800-38A/B/D for crypto, ExCrypt (BSD-3, emoose) headers and issue #5 for crypto names and status only (no code copied), xenia-edge read for ideas only.


---

# Owner: stub-backfill-krnl2
## Round 2, slice 1 (22:20): crypto stubs no game imports

Scope: every xboxkrnl_crypt.cpp stub with no pinned reference and no import in our games (76 rows). The 20 crypt stubs you port from canary (AesCreateKeySchedule/Cbc*/One, BnQwBeSig*, ModInv/ModMul, Parve*, ChainAndSumMac, RotSumSha, GetKey*, GetConsoleType, EccGetCurveParameters, BnDwLePkcs1Format, BnQwNeRsaPrvCrypt) are left out. Round 1 already covered the two nfsmw imports (BnQwNeRsaKeyGen, XeKeysQwNeRsaPrvCrypt).

Sources: canary @2da2519 (credited, portable); ExCrypt (BSD-3 emoose; its SHA-2 is the Gladman licence), **used for ideas and signatures only**. Porting its code would add two notices, so that needs a manager ruling. ExCrypt issue #5 lists the functions nobody has reversed. xenia-edge was used for ideas only, with no code and no credit. FIPS 180-4 and SP 800-38A/B/D are public standards.

Status values: UNSUCCESSFUL 0xC0000001, NOT_IMPLEMENTED 0xC0000002, INVALID_PARAMETER 0xC000000D, ACCESS_DENIED 0xC0000022, NOT_FOUND 0xC0000225.
**Rule for the whole family:** XeKeys* calls reach the hypervisor and key vault, which we don't have. A game should never see a fake success that leaves an output buffer uninitialised. Zero the out-params and return a failure status. The exceptions are flagged below.

## Algorithms (real behaviour possible, no keys needed)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XeCryptSha224Init | 0x396 | `void (XECRYPT_SHA256_STATE* s)` | Same as XeCryptSha256Init with the SHA-224 IV (FIPS 180-4 §5.3.2: c1059ed8 367cd507 3070dd17 f70e5939 ffc00b31 68581511 64f98fa7 befa4fa4). The game then calls Sha256Update and Sha256Final and keeps the first 28 bytes. | Implement: one memcpy of the IV into the state | high | documented |
| XeCryptAesCtr | 0x35f | probably `void (const XECRYPT_AES_STATE*, const u8* in, u32 size, u8* out, u8* counter16)` | AES-CTR (SP 800-38A): ECB-encrypt the counter, XOR it into the data, then add 1 to the 128-bit big-endian counter. The counter is written back. Nobody has reversed this export (ExCrypt #5), so the argument order is inferred from XeCryptAesCbc. | Implement on the existing rijndael code. If the shape is uncertain, a `REX_EXPORT_STUB` with a log is fine because no importer exists | med | clean-room |
| XeCryptAesCbcMac | 0x360 | probably `void (const u8* key16, const u8* in, u32 size, u8* out16)` | CBC-MAC: CBC-encrypt with IV 0 and output the last block. Not reversed. | Leave as a logged stub | low | left |
| XeCryptAesDmMac | 0x361 | unknown | AES Davies-Meyer hash/MAC: H = E_m(H) ⊕ H. Not reversed. | Leave | low | left |
| XeCryptAesGcmInitialize / Update / Finalize | 0x39c / 0x39d / 0x39e | unknown (state, key, iv) / (state, in, size, out) / (state, tag) | AES-GCM (SP 800-38D). Only 2011+ dashboards use it. Not reversed. | Leave. Zero the out tag if implemented later | low | left |
| XeCryptBnDwLeDhModExp | 0x15e | unknown, probably `BOOL (const u32* base, const u32* exp, const u32* mod, u32* out, u32 dwords)` | Diffie-Hellman g^x mod p on little-endian dword bignums. This is the Xbox Live key-exchange primitive. | Leave. If implemented, it can reuse XeCryptBnQwNeModExp's engine after word-order conversion | low | left |
| XeCryptBnDwLeDhEqualBase / DhInvalBase | 0x15c / 0x15d | unknown, BOOL return | Checks a DH public value: equal to the base, or invalid (0, 1, ≥ p−1). | Return FALSE (safe for a checker: "not equal" and "not invalid" respectively, but no caller exists) | low | left |
| XeCryptBnQwNeModExp | 0x167 | probably `BOOL (u64* out, const u64* base, const u64* exp, const u64* mod, u32 qwords)` | Modular exponentiation on native-endian qword bignums. The ModMul port (Montgomery) is the building block: convert to Montgomery form, square and multiply, convert back. | Implement with the ModMul port when krnl2 has it. Otherwise return FALSE and zero out | med | clean-room |
| XeCryptBnQwNeModExpRoot | 0x168 | unknown | CRT variant (two primes): the RSA private-key operation. | Leave. BnQwNeRsaPrvCrypt (canary) covers the real use | low | left |
| XeCryptEccEcdhGenerateKeypair / EcdhExponentiate / EcdsaGenerateSignature / EcdsaVerifySignature | 0x3a0-0x3a3 | unknown, BOOL or NTSTATUS | ECC on the curves XeCryptEccGetCurveParameters returns (P-256/P-384 class). Not reversed. | Verify → FALSE (deny). Generate → failure with zeroed out-params | low | left |

## Key-vault and hypervisor operations (no keys on the Mac)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XeKeysAesCbc | 0x24b | `NTSTATUS (u32 key_num, const u8* in, u32 size, u8* out, u8* feed16, BOOL encrypt)` | AES-CBC with key-vault key `key_num`. The hypervisor only takes whole 16-byte blocks. | Key 0x19 (the one key canary has, used by XeKeysHmacSha) → real CBC. Any other key → UNSUCCESSFUL. size%16 → 0xC8000004 (seen in the edge fork, ideas only, needs confirming) | med | clean-room |
| XeKeysDesCbc / XeKeysDes2Cbc | 0x24d / 0x24c | same shape as XeKeysAesCbc, 8-byte feed | DES / two-key 3DES CBC with a vault key. | UNSUCCESSFUL. DES code exists (2e5f4443) if a key ever appears | med | clean-room |
| XeKeysDesCbcUsingKey / Des2CbcUsingKey | 0x253 / 0x252 | `NTSTATUS (const u8* obscured_key, in, size, out, feed8, BOOL encrypt)` | Same pattern as canary XeKeysAesCbcUsingKey: AES-ECB-decrypt the obscured key with the obfuscation key, then run DES/3DES CBC. | Implement exactly like canary AesCbcUsingKey (portable) with the DES code from 2e5f4443. Des2 uses 16 bytes, so decrypt one AES block = 2×8 DES keys | med | upstream (pattern) |
| XeKeysObfuscate / XeKeysUnObfuscate | 0x254 / 0x255 | `NTSTATUS/BOOL (BOOL roaming, const u8* in, u32 in_size, u8* out, u32* out_size)` (ExCrypt signature) | Protects save and profile data: HMAC-SHA confounder header plus RC4 with key 0x19 (roaming) or the console key. ExCrypt implements it, but porting that code is a ruling. | Clean-room spec is possible later: out = 0x18 header (0x10 HMAC + 8 confounder) + RC4(data). For now UnObfuscate → FALSE, *out_size=0; Obfuscate → UNSUCCESSFUL | med | documented (signature) |
| XeKeysObfuscateEx / UnObfuscateEx | 0x346 / 0x347 | Obfuscate plus an extra key argument | Same with an explicit key. | Same as the plain versions | low | clean-room |
| XeKeysGetMediaID | 0x2b2 | `NTSTATUS (u8* media_id16)` | Returns the disc's media id: the XGD2 media id in default.xex security info. | Return 0xC0052000 ("no media id") and leave the buffer alone. We have no disc, and a game that needs it handles no-disc | med | clean-room |
| XeKeysVerifyRSASignature | 0x258 | `BOOL (u32 key_index, const u8* hash20, const u8* sig)` | Verifies a signature against a built-in Microsoft public key (index 0-3). | Return key_index ≤ 3 (TRUE). We don't have the keys. The dashboard checks language packs with it, a game never does | med | clean-room |
| XeKeysVerifyPIRSSignature | 0x35e | `BOOL (const u8* hash20, const u8* sig)` | PIRS (DLC package) signature check against the Microsoft key. | TRUE. The content loader already skips signatures | med | clean-room |
| XeKeysGetConsoleCertificate | 0x1f | `NTSTATUS (u8* cert, u32* size?)` | Copies the 0x1A8-byte console certificate from the vault. | Zero the buffer; UNSUCCESSFUL | med | clean-room |
| XeKeysGetTruncatedSecondaryConsoleId | 0x363 | `NTSTATUS (u8* out)` | Short hash of the secondary console id. | Write a fixed id derived like XeKeysGetConsoleID (canary has one); SUCCESS | low | clean-room |
| XeKeysGetDigest | 0x245 | `NTSTATUS (u8* out20)` | Key-vault digest. | Zero; UNSUCCESSFUL | low | clean-room |
| XeKeysGetStatus / GetVersions / GetUpdateSequence / GetProtectedFlag | 0x23f / 0x260 / 0x2a2 / 0x29b | `NTSTATUS (u32* out)` (Versions may take two) | Vault status, flash/HV versions, update sequence, a protected flag. | *out = 0; SUCCESS (a zero value is honest for "nothing set") | low | clean-room |
| XeKeysExGetKey / XeKeysExSetKey | 0x28e / 0x28d | same as XeKeysGetKey/SetKey (`NTSTATUS (u16 idx, u8* buf, u32* size)`) | Extended key vault (keys > 0x38). | Get: *size=0, NOT_FOUND. Set: ACCESS_DENIED | med | upstream (GetKey shape) |
| XeKeysSetKey | 0x242 | `NTSTATUS (u16 idx, const u8* buf, u32 size)` | Writes a vault key. | ACCESS_DENIED, no side effect | med | documented (ExKeys signature) |
| XeKeysGenerateRandomKey / GeneratePrivateKey | 0x243 / 0x240 | `NTSTATUS (u16 idx, ...)` | Generates a vault key. | ACCESS_DENIED | low | clean-room |
| XeKeysLoadKeyVault / SaveKeyVault / ExSaveKeyVault | 0x2b3 / 0x23e / 0x28c | `NTSTATUS (...)` | Loads or saves the encrypted key vault to flash. | ACCESS_DENIED, never touch files | med | clean-room |
| XeKeysSaveBootLoader / SaveBootLoaderEx / SaveSystemUpdate / LockSystemUpdate | 0x23d / 0x250 / 0x25d / 0x25e | `NTSTATUS (...)` | Flash writes during a system update. | ACCESS_DENIED. **Never** write anything | high | clean-room |
| XeKeysExecute | 0x25f | `NTSTATUS (const void* payload, u32 size, u64 r4, r5, r6, r7)` | Runs a signed hypervisor payload. | ACCESS_DENIED (0xC0000022) | high | clean-room |
| XeKeysInitializeFuses | 0x23c | `NTSTATUS (void)` | Reads eFuses into the kernel. | SUCCESS, no side effect | low | clean-room |
| XeKeysGetFactoryChallenge / SetFactoryResponse | 0x23a / 0x23b | `NTSTATUS (u8* buf)` | Factory provisioning handshake. | ACCESS_DENIED | high | clean-room |
| XeKeysFcrtLoad / FcrtSave / FcrtSet | 0x31b / 0x31c / 0x31d | `NTSTATUS (...)` | DVD-drive certificate (fcrt.bin) handling. | NOT_FOUND for Load, ACCESS_DENIED for Save/Set | low | clean-room |
| XeKeysDvdAuthAP25InstallTable / AP25GetTableVersion / DvdAuthExActivate / DvdAuthExInstall / DvdAuthExSave | 0x299 / 0x29a / 0x2a3 / 0x33e / 0x33d | `NTSTATUS (...)` | Disc anti-piracy (AP2.5) tables and activation. | GetTableVersion: *out=0, SUCCESS. Others: SUCCESS with no effect (there's no drive to authenticate) | low | clean-room |
| XeKeysRevokeIsDeviceRevoked | 0x32b | `BOOL (const u8* device_id, ...)` | Revocation-list lookup for a storage device. | FALSE (not revoked) | med | clean-room |
| XeKeysRevokeSaveSettings / RevokeUpdateDynamic / SetRevocationList | 0x2af / 0x2ce / 0x27c | `NTSTATUS (...)` | Updates the revocation list. | SUCCESS, no effect | low | clean-room |
| XeKeysSecurityInitialize / LoadSettings / SaveSettings | 0x292 / 0x293 / 0x294 | `NTSTATUS (...)` | Security-violation (tamper) bookkeeping. | SUCCESS, no effect | low | clean-room |
| XeKeysSecurityGetDetected / GetActivated | 0x296 / 0x298 | `NTSTATUS (u32* out)` | Tamper "detected" / "activated" bitmasks. | *out = 0 (nothing detected), SUCCESS | med | clean-room |
| XeKeysSecuritySetDetected / SetActivated / SetStat | 0x295 / 0x297 / 0x2d1 | `NTSTATUS (u32 ...)` | Records a tamper event. | SUCCESS, ignored | low | clean-room |
| XeKeysSetProtectedFlag | 0x29c | `NTSTATUS (u32 flag)` | — | SUCCESS, ignored | low | clean-room |
| DevAuthGetStatistics | 0x329 | `NTSTATUS (void* stats)` | Device-authentication (memory unit / USB) counters. | Size unknown, so write nothing; return NOT_IMPLEMENTED | low | clean-room |
| DevAuthShouldAlwaysEnforce | 0x359 | `BOOL (void)` | Whether device auth is always enforced. | FALSE | med | clean-room |

Notes for krnl2:
- Two rows are worth real code: **Sha224Init** (a few lines) and **DesCbcUsingKey/Des2CbcUsingKey** (canary pattern + your DES). **AesCtr** and **BnQwNeModExp** are worth it only as a byproduct of the AES and ModMul ports.
- Everything else: replace the plain `REX_EXPORT_STUB` (junk r3 = first argument, which reads as success with a bogus pointer) with the fixed results above. Plain XeKeys* NTSTATUS returns are checked `< 0`, so UNSUCCESSFUL and ACCESS_DENIED fail as intended.
- Signatures marked "probably" or "unknown" come from no public reverse; don't add argument handling beyond the return value for those.


## Round 2, slice 6 (2026-11-26 22:36): krnl2 misc/video/hid/hal functions no game of ours imports (255 rows)

- Failure code for NTSTATUS functions: 0xC0000001 (STATUS_UNSUCCESSFUL), or 0xC000009D (STATUS_DEVICE_NOT_CONNECTED) for absent hardware. Negative NTSTATUS fails both NT_SUCCESS and !=0 checks.
- "Register*" rows: accept the callback and return 0, but never call it. Our Mac has no such hardware event.
- Never write anything outside memory: KeBlowFuses and EEPROM/flash writes fail with access denied.

#### (specified) (39)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| ExCancelAlarm | 0x2be | BOOL (EX_ALARM*) | disarm | KeCancelTimer | L | clean-room |
| ExFreeDebugPool | 0x364 | void (void*) | debug pool free | SystemHeapFree | M | clean-room |
| ExInitializeAlarm | 0x2bf | void (EX_ALARM*, ...) | init alarm | zero struct, init its KTIMER/KDPC with our KeInitializeTimerEx/KeInitializeDpc | L | clean-room |
| ExIsBetaFeatureEnabled | 0x239 | BOOL (DWORD) | beta flags | 0 | H | clean-room |
| ExReadModifyWriteXConfigSettingUlong | 0x2bc | NTSTATUS (WORD category, WORD setting, DWORD keep_mask, DWORD set_bits) | value = (value & keep_mask) \| set_bits on an XConfig u32 | port canary: read via our ExGetXConfigSetting path, write back (in-memory only, never to a file of the user's); return 0 | H | upstream |
| ExRegisterThreadNotification | 0x14 | NTSTATUS (EX_THREAD_REGISTRATION*, BOOL register) | callback on thread create/delete | store callbacks; call them from our thread create/exit path. Minimal: 0, never call | M | clean-room |
| ExRegisterXConfigNotification | 0x2d0 | NTSTATUS (...) | XConfig change callback | 0, never called (config never changes at runtime) | M | clean-room |
| ExSetAlarm | 0x2c0 | void (EX_ALARM*, ...) | arm | KeSetTimer | L | clean-room |
| ExSetBetaFeaturesEnabled | 0x42 | void (...) | set | no-op | H | clean-room |
| ExTerminateTitleProcess | 0x1a | void (DWORD code) | kill title | clean exit with code (same path as XamLoaderTerminateTitle if we have it) | M | documented |
| HalOpenCloseODDTray | 0x24 | void (DWORD open) | opens/closes the DVD tray | no-op + log (canary sets SMC tray state; we have no SMC model) | H | upstream |
| HalSendSMCMessage | 0x29 | void (X_SMC_DATA* msg, X_SMC_DATA* resp) | SMC mailbox command (16-byte msg/resp) | NULL msg -> return. Else zero resp and set resp[0]=msg[0] (echo the command id). No per-command values: the reply layouts are only in canary's SMC model, port that if a game ever imports this | M | upstream |
| HidGetCapabilities | 0x1ea | DWORD (...) | HID caps | 0xC000009D | M | clean-room |
| HidReadKeys | 0x1eb | DWORD (DWORD, void*, void*) | USB keyboard keys | 0xC000009D STATUS_DEVICE_NOT_CONNECTED (canary; callers map to 0x48F) | H | upstream |
| HidReadMouseChanges | 0x273 | DWORD (...) | USB mouse | 0xC000009D | M | upstream |
| KeBlowFuses | 0x50 | NTSTATUS (...) | burn eFuses | never: return 0xC0000022 STATUS_ACCESS_DENIED | H | clean-room |
| KeCallAndBlockOnDpcRoutine | 0x375 | void (PKDEFERRED_ROUTINE fn, void* ctx) | run a routine at DPC level and wait | call fn(ctx) inline | M | clean-room |
| KeCallAndWaitForDpcRoutine | 0x376 | void (fn, ctx) | same | call inline | M | clean-room |
| KeCreateUserMode | 0x58 | NTSTATUS (...) | create context | 0 | M | clean-room |
| KeDeleteUserMode | 0x5b | NTSTATUS (...) | delete context | 0 | M | clean-room |
| KeEnterUserMode | 0x60 | NTSTATUS (...) | switch to user mode for a callback | 0, no effect (we have one privilege level) | M | clean-room |
| KeExecuteOnProtectedStack | 0x35d | void/NTSTATUS (fn, ctx) | run on separate stack | call fn(ctx) inline; return its result | M | clean-room |
| KeGetPRVRegister | 0x68 | DWORD () | processor version | 0x00710800 | M | documented |
| KeGetSpecialPurposeRegister | 0x6a | u64 (DWORD spr) | read SPR | PVR (287) -> 0x00710800 (Xenon); TB -> our timebase; else 0 | M | documented |
| KeLeaveUserMode | 0x7e | NTSTATUS (...) | back | 0 | M | clean-room |
| KeSetPowerMode | 0xa0 | NTSTATUS (DWORD) | power | 0 | H | clean-room |
| KeSetSpecialPurposeRegister | 0xa5 | void (DWORD spr, u64) | write SPR | no-op | H | clean-room |
| MicDeviceRequest | 0x2b1 | NTSTATUS (X_MIC_DEVICE*) | mic device requests | port canary: NULL -> 0xC000000D; user_index>4 -> 0xC000000D; request_type > max -> 0xC0000010; state = MicNotConnected; GetStatus -> 0; start/data -> not connected status | H | upstream |
| VdBlockUntilGUIIdle | 0x1b0 | void () | wait for system GUI | return immediately | H | clean-room |
| VdDisplayFatalError | 0x1b2 | void (DWORD code) | console fatal error screen (E-codes) | log "fatal video error code" and exit cleanly, like XamShowDirtyDiscErrorUI | M | clean-room |
| VdEnumerateVideoModes | 0x270 | DWORD (...) | list display modes | one mode = the VdQueryVideoMode result; count out = 1 | L | clean-room |
| VdGet3dVideoFormat | 0x367 | DWORD (DWORD* fmt) | 3D TV format | *fmt=0 (2D); return 0 | H | clean-room |
| VdGetOption | 0x2d9 | DWORD (DWORD id, DWORD* value) | video option read | *value=0; return 0 | M | clean-room |
| VdQueryRealVideoMode | 0x2d2 | void (X_VIDEO_MODE*) | real (not title-scaled) video mode | forward to VdQueryVideoMode (canary passes real=true; we have one mode, so same output) | H | upstream |
| VdQueryVideoCapabilities | 0x365 | DWORD () | capability bits | 0, same as XGetVideoCapabilities_entry | M | clean-room |
| VdSet3dVideoFormat | 0x369 | DWORD (DWORD) | set | 0 | H | clean-room |
| VdSetOption | 0x2da | DWORD (DWORD id, DWORD value) | video option write | 0, ignore | M | clean-room |
| VdTurnDisplayOff | 0x1dd | void () | display off | no-op (never blank the Mac window) | H | clean-room |
| VdTurnDisplayOn | 0x1de | void () | display on | no-op | H | clean-room |

#### Boot animation (4)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| AniBlockOnAnimation | 0x262 | void/NTSTATUS (...) | console boot logo animation | no-op; NTSTATUS ones 0 | H | clean-room |
| AniSetLogo | 0x265 | void/NTSTATUS (...) | console boot logo animation | no-op; NTSTATUS ones 0 | H | clean-room |
| AniStartBootAnimation | 0x2a6 | void/NTSTATUS (...) | console boot logo animation | no-op; NTSTATUS ones 0 | H | clean-room |
| AniTerminateAnimation | 0x263 | void/NTSTATUS (...) | console boot logo animation | no-op; NTSTATUS ones 0 | H | clean-room |

#### Driver plumbing (Drv*, *DeviceRequest) (21)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| DetroitDeviceRequest | 0x30f | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvBindToUser | 0x279 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvDeviceConfigChange | 0x290 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvGetContentStorageNotification | 0x210 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvSetAudioLatencyCallback | 0x35b | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvSetAutobind | 0x20f | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvSetContentStorageCallback | 0x20e | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvSetDeviceConfigChangeCallback | 0x28f | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvSetMicArrayStartCallback | 0x328 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvSetSysReqCallback | 0x20c | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvSetUserBindingCallback | 0x20d | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| DrvXenonButtonPressed | 0x278 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| EmaExecute | 0x362 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| McaDeviceRequest | 0x30e | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| NomnilGetExtension | 0x2f8 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| NomnilSetLed | 0x306 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| NomnilStartCloseDevice | 0x2f9 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| NullCableRequest | 0x32a | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| RmcDeviceRequest | 0x2e1 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| TidDeviceRequest | 0x377 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |
| TitleDeviceAuthRequest | 0x383 | NTSTATUS (...) | USB/IR peripheral drivers and XAM driver callbacks | Set*/Bind* 0 (callbacks never fire); *DeviceRequest -> 0xC000009D STATUS_DEVICE_NOT_CONNECTED | H | clean-room |

#### ETX event tracing (11)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| EtxBufferRegister | 0x33a | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxBufferUnregister | 0x33b | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxConsumerDisableEventType | 0x32d | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxConsumerEnableEventType | 0x32e | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxConsumerFlushBuffers | 0x336 | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxConsumerProcessLogs | 0x32f | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxConsumerRegister | 0x330 | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxConsumerUnregister | 0x331 | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxProducerLogV | 0x333 | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxProducerLogXwpp | 0x337 | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |
| EtxProducerLogXwppV | 0x338 | NTSTATUS/void (...) | event tracing producer/consumer | 0 / no-op | H | clean-room |

#### HAL (power, SMC, EEPROM, PCI) (23)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| HalCallBackgroundModeNotificationRoutines | 0x2aa | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalClampUnclampOutputDACs | 0x2a7 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalConfigureVeDevice | 0x395 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalFinalizePowerLossRecovery | 0x2ba | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalGetMemoryInformation | 0x2ac | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalGetNotedArgonErrors | 0x317 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalGetPowerUpCause | 0x26c | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalGpioControl | 0x23 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalIsExecutingPowerDownDpc | 0x267 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalNotifyAddRemoveBackgroundTask | 0x2a9 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalNotifyBackgroundModeTransitionComplete | 0x2b5 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalPowerDownToBackgroundMode | 0x2a8 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalReadArgonEeprom | 0x319 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalReadWritePCISpace | 0x25 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalRegisterBackgroundModeTransitionCallback | 0x2a5 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalRegisterHdDvdRomNotification | 0x291 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalRegisterPowerDownCallback | 0x27d | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalRegisterPowerDownNotification | 0x26 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalRegisterSMCNotification | 0x27 | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalRegisterXamPowerDownCallback | 0x2bd | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalSetAudioEnable | 0x2a | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalSetPowerLossRecovery | 0x2bb | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |
| HalWriteArgonEeprom | 0x31a | NTSTATUS/void (...) | platform hardware | Register* 0 (never fire); Get* zero outs + 0; Read/WriteArgonEeprom/ReadWritePCISpace/GpioControl 0xC0000001 (STATUS_UNSUCCESSFUL); PowerDown/SetAudioEnable no-op | H | clean-room |

#### IPTV crypto (5)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| IptvGetAesCtrTransform | 0x2c6 | NTSTATUS (...) | IPTV DRM keys | 0xC0000001 (STATUS_UNSUCCESSFUL) | H | clean-room |
| IptvGetSessionKeyHash | 0x2d5 | NTSTATUS (...) | IPTV DRM keys | 0xC0000001 (STATUS_UNSUCCESSFUL) | H | clean-room |
| IptvSetBoundaryKey | 0x2c3 | NTSTATUS (...) | IPTV DRM keys | 0xC0000001 (STATUS_UNSUCCESSFUL) | H | clean-room |
| IptvSetSessionKey | 0x2c4 | NTSTATUS (...) | IPTV DRM keys | 0xC0000001 (STATUS_UNSUCCESSFUL) | H | clean-room |
| IptvVerifyOmac1Signature | 0x2c5 | NTSTATUS (...) | IPTV DRM keys | 0xC0000001 (STATUS_UNSUCCESSFUL) | H | clean-room |

#### Ke (PPU/SOC registers, perf monitor) (12)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| KeDisablePFMInterrupt | 0x29e | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeEnablePFMInterrupt | 0x29d | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeEnablePPUPerformanceMonitor | 0x5e | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeGetPMWRegister | 0x67 | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeGetSocRegister | 0x69 | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeGetVidInfo | 0x2b4 | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeRegisterSwapNotification | 0x384 | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeSetPMWRegister | 0x9f | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeSetPRVRegister | 0xa1 | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeSetPageRelocationCallback | 0x380 | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeSetProfilerISR | 0x29f | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |
| KeSetSocRegister | 0xa4 | varies | hardware registers and perf monitor | Get* 0; Set*/Enable*/Disable* no-op; Register* 0 | M | clean-room |

#### MTP device (media players) (9)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| MtpdBeginTransaction | 0x211 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdCancelTransaction | 0x212 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdEndTransaction | 0x213 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdGetCurrentDevices | 0x214 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdReadData | 0x215 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdReadEvent | 0x216 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdResetDevice | 0x217 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdSendData | 0x218 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |
| MtpdVerifyProximity | 0x219 | NTSTATUS (...) | MTP transactions | GetCurrentDevices 0 devices; others 0xC000009D | H | clean-room |

#### NIC driver (13)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| NicAttach | 0x202 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicDetach | 0x203 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicFlushXmitQueue | 0x206 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicGetLinkState | 0x208 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicGetOpt | 0x20a | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicGetStats | 0x209 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicRegisterDevice | 0x2e3 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicSetOpt | 0x20b | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicSetUnicastAddress | 0x201 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicShutdown | 0x207 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicUnregisterDevice | 0x303 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicUpdateMcastMembership | 0x205 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |
| NicXmit | 0x204 | NTSTATUS (...) | network card | GetLinkState: 1 (up, matching XNetGetEthernetLinkStatus_entry); GetOpt/GetStats zero outs 0; Xmit/Attach 0xC0000001 (STATUS_UNSUCCESSFUL); others 0 | M | clean-room |

#### USB stack (31)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| UsbdAddDeviceComplete | 0x2e4 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdCallAndBlockOnDpcRoutine | 0x2f5 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdCancelAsyncTransfer | 0x2e5 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdCancelTimer | 0x37e | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdEnableDisableRootHubPort | 0x339 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetDeviceDescriptor | 0x2f7 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetDeviceRootPortType | 0x366 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetDeviceSpeed | 0x2e6 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetDeviceTopology | 0x2e7 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetEndpointDescriptor | 0x2e8 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetNatalHardwareVersion | 0x373 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetNatalHub | 0x372 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetPortDeviceNode | 0x371 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetRequiredDrivers | 0x2f2 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdGetRootHubDeviceNode | 0x370 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdIsDeviceAuthenticated | 0x2e9 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdNatalHubRegisterNotificationCallback | 0x374 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdOpenDefaultEndpoint | 0x2ea | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdOpenEndpoint | 0x2eb | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdQueueAsyncTransfer | 0x2ec | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdQueueCloseDefaultEndpoint | 0x2ed | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdQueueCloseEndpoint | 0x2ee | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdQueueIsochTransfer | 0x37f | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdRegisterDriverObject | 0x2f3 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdRemoveDeviceComplete | 0x2ef | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdResetDevice | 0x2f6 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdResetEndpoint | 0x37c | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdSetTimer | 0x37d | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdTitleDriverResetAllUnrecognizedPorts | 0x37a | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdTitleDriverSetUnrecognizedPort | 0x37b | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |
| UsbdUnregisterDriverObject | 0x2f4 | NTSTATUS (...) | USB host driver | no USB devices: Register* 0; Get*/Open*/Queue* 0xC000009D; Cancel*/Reset* 0 | H | clean-room |

#### Video (Vd*) set/register (25)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| VdEnableClosedCaption | 0x1b3 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdEnableDisablePowerSavingMode | 0x1b5 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdEnableHDCP | 0x271 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdEnableWMAProOverHDMI | 0x2ae | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdGenerateGPUCSCCoefficients | 0x1b7 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdInitializeScaler | 0x1c4 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdReadWriteHSIOCalibrationFlag | 0x1cc | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdRegisterGraphicsNotification | 0x1cd | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdRegisterHDCPNotification | 0x272 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdRegisterXamGraphicsNotification | 0x1ce | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSendClosedCaptionData | 0x1cf | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetCGMSOption | 0x1d0 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetCGMSState | 0x2d6 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetColorProfileAdjustment | 0x1d1 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetCscMatricesOverride | 0x1d2 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetHDCPOption | 0x1d6 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetHDCPRevocationList | 0x2a1 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetMacrovisionOption | 0x1d7 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetSCMSState | 0x2d7 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetStudioRGBMode | 0x379 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetWSS2Data | 0x36a | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetWSSData | 0x1da | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdSetWSSOption | 0x1db | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdStartDisplayDiscovery | 0x2a0 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |
| VdWriteDVERegisterUlong | 0x1e0 | NTSTATUS/void (...) | scaler, HDCP, CGMS/WSS, closed caption, colour | 0 / no-op; registered callbacks never fire | H | clean-room |

#### Video (Vd*) get/read (6)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| VdGetClosedCaptionReadyStatus | 0x1b8 | NTSTATUS (..., out*) | display queries | zero outs; return 0 | M | clean-room |
| VdGetDisplayDiscoveryData | 0x27e | NTSTATUS (..., out*) | display queries | zero outs; return 0 | M | clean-room |
| VdGetDisplayModeOverride | 0x1bb | NTSTATUS (..., out*) | display queries | zero outs; return 0 | M | clean-room |
| VdGetWSS2Data | 0x368 | NTSTATUS (..., out*) | display queries | zero outs; return 0 | M | clean-room |
| VdReadDVERegisterUlong | 0x1cb | NTSTATUS (..., out*) | display queries | zero outs; return 0 | M | clean-room |
| VdReadEEDIDBlock | 0x26f | NTSTATUS (..., out*) | display queries | zero outs; return 0 | M | clean-room |

#### Video/voice encoder handlers (4)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| VeSetHandlers | 0x394 | void (...) | handler registration | no-op | H | clean-room |
| VgcHandler_SetHandlers | 0x389 | void (...) | handler registration | no-op | H | clean-room |
| VvcHandlerCancelTransfers | 0x38a | void (...) | handler registration | no-op | H | clean-room |
| VvcHandlerRetrieveVoiceExtension | 0x38b | void (...) | handler registration | no-op | H | clean-room |

#### Wi-Fi (12)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| WifiBeginAuthentication | 0x2fa | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiCalculateRegulatoryDomain | 0x307 | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiChannelToFrequency | 0x309 | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiCheckCounterMeasures | 0x2fb | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiChooseAuthenCipherSetFromBSSID | 0x2fc | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiCompleteAuthentication | 0x2fd | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiDeduceNetworkType | 0x302 | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiGetAssociationIE | 0x2fe | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiOnMICError | 0x2ff | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiPrepareAuthenticationContext | 0x300 | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiRecvEAPOLPacket | 0x301 | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |
| WifiSelectAdHocChannel | 0x308 | NTSTATUS (...) | Wi-Fi auth and regulatory | 0xC0000001 (STATUS_UNSUCCESSFUL); ChannelToFrequency: 2407+5*ch MHz (ch 14 -> 2484), 5 GHz 5000+5*ch | M | documented |

#### XInputd (pad driver) (32)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XInputdControl | 0x2e0 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFCancelIo | 0x288 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFDeviceControl | 0x286 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFEffectOperation | 0x285 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFGetDeviceInfo | 0x282 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFSetDeviceGain | 0x287 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFSetEffect | 0x283 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFSetRumble | 0x289 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdFFUpdateEffect | 0x284 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdGetCapabilities | 0x1e5 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdGetDevicePid | 0x316 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdGetDeviceStats | 0x1ec | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdGetFailedConnectionOrBind | 0x385 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdGetLastTextInputTime | 0x2ad | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdGetTextDeviceKeyLocks | 0x2c9 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdNotify | 0x1e8 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdPassThroughRFCommand | 0x24a | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdPowerDownDevice | 0x261 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdRawState | 0x1e9 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdReadState | 0x1e6 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdReadTextKeystroke | 0x277 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdResetDevice | 0x1ed | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSendStayAliveRequest | 0x27f | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetFailedConnectionOrBindCallback | 0x386 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetMinMaxAuthDelay | 0x388 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetRFPowerMode | 0x1ef | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetRadioFrequency | 0x1f0 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetRingOfLight | 0x1ee | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetTextDeviceKeyLocks | 0x2c8 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetTextMessengerIndicator | 0x2b0 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdSetWifiChannel | 0x305 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |
| XInputdWriteState | 0x1e7 | NTSTATUS (...) | low-level controller driver under XamInput | games use XamInput* (implemented); these: Get*/Read* 0xC000009D for absent users, else zero outs; Set*/Notify 0 | M | clean-room |

#### XVoiced (headset driver) (8)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XVoicedActivate | 0x1e4 | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |
| XVoicedClose | 0x1e3 | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |
| XVoicedGetBatteryStatus | 0x281 | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |
| XVoicedGetDirectionalData | 0x327 | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |
| XVoicedHeadsetPresent | 0x1e1 | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |
| XVoicedIsActiveProcess | 0x35c | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |
| XVoicedSendVPort | 0x280 | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |
| XVoicedSubmitPacket | 0x1e2 | NTSTATUS (...) | headset driver under XamVoice | HeadsetPresent 0; IsActiveProcess 0; others 0xC000009D | H | clean-room |


---

# Owner: stub-backfill-krnl
## Round 2, slice 2 (22:25): krnl stubs no game imports (Rtl, Ke, Io, Nt/Ob, Mm, Xex, XAudio, Dbg, data exports)

Scope: every krnl-owned xboxkrnl stub with no pinned reference and no import by our games (≈200). Sources: Microsoft WDK/Win32/CRT public docs (`documented`); canary @2da2519 (credited); xenia-edge (ideas only; its export list marks which ones another emulator found worth doing). Our own SDK helpers to reuse are named in each row.

Statuses: SUCCESS 0, TIMEOUT 0x102, NO_MORE_ENTRIES 0x8000001A, UNSUCCESSFUL 0xC0000001, NOT_IMPLEMENTED 0xC0000002, INVALID_DEVICE_REQUEST 0xC0000010, BUFFER_TOO_SMALL 0xC0000023, OBJECT_NAME_NOT_FOUND 0xC0000034, PRIVILEGE_NOT_HELD 0xC0000061, NOT_SUPPORTED 0xC00000BB, NOT_FOUND 0xC0000225.
Guest STRING / UNICODE_STRING = `{be u16 Length; be u16 MaximumLength; be u32 Buffer}` (lengths in bytes).

## Rtl strings and CRT (real behaviour, cheap)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| RtlAppendStringToString | 0x115 | `NTSTATUS (STRING* dst, const STRING* src)` | Copies src->Length bytes to dst->Buffer+dst->Length and adds them to Length. No terminator. If dst->Length+src->Length > MaximumLength, returns BUFFER_TOO_SMALL and leaves dst alone. | Implement | high | documented |
| RtlAppendUnicodeStringToString | 0x116 | `NTSTATUS (UNICODE_STRING* dst, const UNICODE_STRING* src)` | Same as above for UTF-16 (byte lengths). NT also writes a L'\0' when there is room after the new Length. | Implement | high | documented |
| RtlAppendUnicodeToString | 0x117 | `NTSTATUS (UNICODE_STRING* dst, const be_u16* src)` | Appends a 0-terminated wide string (src NULL → SUCCESS, no change). Terminator written if room. BUFFER_TOO_SMALL if it won't fit. | Implement | high | documented |
| RtlCompareUnicodeString | 0x11e | `LONG (const UNICODE_STRING* a, const UNICODE_STRING* b, BOOLEAN case_insensitive)` | Compares char by char (upcased if ci) over min length. Returns the char difference, else the length difference. | Implement (towupper on BMP chars). **Side finding:** our RtlCompareString_entry (xboxkrnl_rtl.cpp:105) takes raw `char*`, but the WDK shape is `STRING*`. If the 360 matches NT, that existing function is wrong. Check a caller before copying its shape | high | documented |
| RtlCompareUnicodeStringN | 0x11f | probably `LONG (const be_u16* a, u32 a_chars, const be_u16* b, u32 b_chars, BOOLEAN ci)` | Xbox-only: the same comparison on raw buffers; length 0xFFFF means "wcslen" (as in RtlCompareStringN). | Implement mirroring RtlCompareStringN_entry (xboxkrnl_rtl.cpp:112). **Side finding:** that function computes len1/len2 but then uses `std::min(string_1_len, string_2_len)` (the raw values), so the 0xFFFF case compares 0xFFFF bytes. Don't copy that bug | med | clean-room |
| RtlCompareUtf8ToUnicode | 0x120 | probably `LONG (const char* utf8, u32 bytes, const be_u16* w, u32 chars, BOOLEAN ci)` | Xbox-only: compares a UTF-8 string with a UTF-16 one. | Leave logged | low | left |
| RtlCreateUnicodeString | 0x123 | `BOOLEAN (UNICODE_STRING* dst, const be_u16* src)` | Allocates (wcslen+1)*2 from pool (ExAllocatePool tag), copies with terminator, Length=bytes w/o NUL, Max=Length+2. FALSE if the allocation fails. Freed by RtlFreeUnicodeString. | Implement with SystemHeapAlloc, because RtlFreeUnicodeString_entry (xboxkrnl_rtl.cpp:166) frees with SystemHeapFree | high | documented |
| RtlUnicodeToUtf8 | 0x145 | probably `NTSTATUS (char* dst, u32 dst_bytes, u32* written, const be_u16* src, u32 src_bytes)` (RtlUnicodeToMultiByteN shape) | UTF-16BE → UTF-8, stops at dst_bytes. *written = bytes produced. | Implement with the existing UTF converter. Shape is inferred, so log the first call | med | clean-room |
| RtlUnicodeToUtf8Size | 0x146 | probably `NTSTATUS (u32* bytes, const be_u16* src, u32 src_bytes)` (RtlUnicodeToMultiByteSize shape) | UTF-8 length of the input. | Implement alongside | med | clean-room |
| _scprintf / _vscprintf | 0x139 / 0x14c | `int (const char* fmt, ...)` / `int (const char* fmt, va_list)` | Number of chars the format would produce, without the NUL. Nothing written. | Implement with `format_core` (xboxkrnl_strings.cpp:43) into a counting sink. The `REX_HOOK_RAW(__imp__sprintf)` pattern (line 83) handles stack varargs | high | documented (MS CRT) |
| _scwprintf | 0x13c | `int (const wchar_t* fmt, ...)` | Wide version, counts wchar_t. | Same with the wide format path (the existing _vswprintf code) | high | documented |

## Rtl exceptions and stack walking (no unwinder in a recomp)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| RtlRaiseStatus | 0x137 | `void (NTSTATUS status)` | Raises a non-continuable exception with that code. Never returns. | Build an X_EXCEPTION_RECORD{code=status, flags=1} and call RtlRaiseException_entry (xboxkrnl_debug.cpp:129), which already breaks for unknown codes | high | documented |
| RtlAssert | 0x118 | `void (const char* expr, const char* file, u32 line, const char* msg)` | Checked-build assert. Prints and breaks into the debugger, otherwise continues. | Log `ASSERT: expr (file:line) msg` at warning level and continue (no debugger) | high | documented |
| RtlCaptureStackBackTrace | 0x2cd | `u16 (u32 skip, u32 count, u32* frames, u32* hash)` | Walks guest frames. Returns the number captured. | Return 0, *hash=0 if non-null. Guest frames aren't walkable | high | documented |
| RtlGetCallersAddress | 0x129 | `void (u32* caller, u32* callers_caller)` | — | Write 0 to both | high | documented |
| RtlLookupFunctionEntry | 0x131 | `RUNTIME_FUNCTION* (u32 pc, ...)` | Looks up .pdata. | Return 0 (NULL). Callers treat that as a leaf function | med | documented |
| RtlVirtualUnwind | 0x14b | NT PPC shape `u32 (u32 pc, RUNTIME_FUNCTION*, CONTEXT*, BOOLEAN* in_function, u32* establisher_frame, ...)` | Unwinds one frame. | Return 0, leave the context alone. Never reached when LookupFunctionEntry returns NULL | med | documented |
| RtlSetVectoredExceptionHandler / RtlClearVectoredExceptionHandler | 0x36d / 0x36e | probably `u32 (u32 handler)` / `u32 (void)` | Xbox-only single vectored handler. Set returns the old one. | Keep one static u32, return the old value. Note that we never call it (no guest exceptions) | low | clean-room |

## Ke threading, queues, caches

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| KeFlushCacheRange / KeSweepDcacheRange / KeFlushCurrentEntireTb / KeFlushEntireTb / KeFlushMultipleTb / KeFlushUserModeCurrentTb / KeFlushUserModeTb | 0x61 / 0xaa / 0x62 / 0x63 / 0x2d8 / 0x64 / 0x65 | `void (void* addr, u32 size)` or `void (void)` | Cache and TLB maintenance. | No-op (`REX_EXPORT_STUB_NOOP`-style: void return) | high | documented |
| KeSweepIcacheRange | 0xab | `void (void* addr, u32 size)` | Instruction-cache sweep after writing code. | No-op, but log once: this means self-modifying or generated code, which a recomp can't run | high | documented |
| KeStallExecutionProcessor | 0xa8 | `void (u32 microseconds)` | Busy-wait. | std::this_thread::sleep_for(us) (or a spin under 50 us) | high | documented |
| KeIpiGenericCall | 0x7c | `u32 (u32 (*fn)(u32 ctx), u32 ctx)` | Runs fn on every processor at IPI level and returns the current CPU's result. | Call fn once on the calling thread via the guest-call helper and return its r3 | med | documented |
| KeInitializeQueue | 0x73 | `void (KQUEUE* q, u32 max_threads)` | Initialises a dispatcher queue: header type 4, entry list, count. | Back it with the IoCompletion machinery (NtSetIoCompletion_entry / NtRemoveIoCompletion_entry, xboxkrnl_io.cpp:906/924). Otherwise leave | med | documented |
| KeInsertQueue / KeInsertHeadQueue | 0x79 / 0x78 | `s32 (KQUEUE* q, LIST_ENTRY* e)` | Queues e at the tail or head and wakes one waiter. Returns the previous signal state. | As above | med | documented |
| KeRemoveQueue | 0x8d | `LIST_ENTRY* (KQUEUE* q, u8 wait_mode, s64* timeout)` | Dequeues, waiting up to timeout. On timeout it returns `(LIST_ENTRY*)STATUS_TIMEOUT` (0x102). | As above | med | documented |
| KeRundownQueue | 0x94 | `LIST_ENTRY* (KQUEUE* q)` | Empties the queue and returns the first entry of the remaining list (NULL if empty). | As above | med | documented |
| KeInitializeDeviceQueue / KeInsertDeviceQueue / KeInsertByKeyDeviceQueue / KeRemoveDeviceQueue / KeRemoveByKeyDeviceQueue / KeRemoveEntryDeviceQueue | 0x6e / 0x77 / 0x76 / 0x8b / 0x8a / 0x8c | NT shapes: `void (KDEVICE_QUEUE*)`, `BOOLEAN (q, KDEVICE_QUEUE_ENTRY*)`, `BOOLEAN (q, e, u32 key)`, `entry* (q)`, `entry* (q, u32 key)`, `BOOLEAN (q, e)` | Driver-side IRP queues: Insert returns FALSE and marks Busy when idle, otherwise queues; Remove pops or clears Busy. | Leave logged: driver-only, and the 360 struct layout isn't public | low | left |
| KeAlertThread | 0x4f | `BOOLEAN (KTHREAD* t, u8 mode)` | Sets the thread's alerted flag and wakes an alertable wait with STATUS_ALERTED. Returns the previous flag. | Return FALSE, no effect (we have no alertable waits) | med | documented |
| KeAlertResumeThread | 0x4e | `u32 (KTHREAD* t)` | Alert + resume. Returns the previous suspend count. | Call the existing resume path (NtResumeThread logic) and return its count | med | documented |
| KeTestAlertThread | 0xac | `BOOLEAN (u8 mode)` | Tests and clears the alerted flag. | FALSE | high | documented |
| KeBoostPriorityThread | 0x51 | `void (KTHREAD* t, s32 increment)` | Temporary priority boost. | No-op | high | documented |
| KeSetPriorityClassThread | 0xa2 | probably `u32 (KTHREAD* t, u32 class)` | Xbox-only priority class. | Return 0, no effect | low | clean-room |
| KeSetEventBoostPriority | 0x9e | `void (KEVENT* e, KTHREAD** boosted)` | Sets the event and boosts the waiter. | `KeSetEvent_entry(e, 1, 0)` (xboxkrnl_threading.cpp:475). Write 0 to *boosted if non-null | high | documented |
| KeQueryBackgroundProcessors / KeSetBackgroundProcessors | 0x80 / 0x98 | probably `u32 (void)` / `void (u32 mask)` | Hardware threads lent to the system for background work. | Query → 0; Set → no-op (edge implements both; ideas only) | low | clean-room |
| KeRegisterDriverNotification | 0x86 | unknown | — | Leave | low | left |
| KeContextFromKframes / KeContextToKframes | 0x56 / 0x57 | kernel-debugger frame ↔ CONTEXT conversion | — | Leave (edge implements; no use without a debugger) | low | left |
| KiApcNormalRoutineNop_ | 0x19d | `void (u32, u32, u32)` | Empty APC routine. | No-op | high | documented |

## Io (no drivers on the Mac)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| IoCreateFile | 0x38 | NtCreateFile's arguments + `u32 options` | The kernel-mode form of NtCreateFile. | Forward to NtCreateFile_entry (xboxkrnl_io.cpp:491) and ignore `options` (edge does the same: ideas only) | high | documented |
| IoAllocateIrp / IoBuildAsynchronousFsdRequest / IoBuildDeviceIoControlRequest / IoBuildSynchronousFsdRequest | 0x2f / 0x30 / 0x31 / 0x32 | return `IRP*` | Builds an IRP for a driver. | Return 0 (NULL = allocation failed; callers check it) | high | documented |
| IoCallDriver / IoSynchronousFsdRequest | 0x33 / 0x4c | `NTSTATUS (DEVICE_OBJECT*, IRP*)` / `NTSTATUS (DEVICE_OBJECT*, u32 major, ...)` | Sends an IRP to a driver. | INVALID_DEVICE_REQUEST | high | documented |
| IoFreeIrp / IoInitializeIrp / IoQueueThreadIrp / IoStartPacket / IoStartNextPacket / IoStartNextPacketByKey | 0x3f / 0x40 / 0x43 / 0x4a / 0x48 / 0x49 | void | IRP housekeeping. | No-op | high | documented |
| IoAcquireCancelSpinLock / IoReleaseCancelSpinLock | 0x2b6 / 0x2b7 | `void (u8* old_irql)` / `void (u8 irql)` | — | Acquire writes 0 to *old_irql; Release no-op | high | documented |
| IoAcquireDeviceObjectLock / IoReleaseDeviceObjectLock | 0x2e / 0x44 | `void (DEVICE_OBJECT*)` | — | No-op | med | documented |
| IoSetIoCompletion | 0x46 | `NTSTATUS (void* io_completion_obj, u32 key, u32 apc_ctx, NTSTATUS status, u32 info)` | Kernel-mode NtSetIoCompletion (takes an object, not a handle). | Resolve the object to its handle and call NtSetIoCompletion_entry. If that resolution is awkward, UNSUCCESSFUL | med | documented |
| NtCancelIoFileEx | 0x2b9 | `NTSTATUS (u32 handle, IO_STATUS_BLOCK* which, IO_STATUS_BLOCK* out)` | Cancels one pending I/O. | NOT_FOUND (all our I/O completes synchronously, so nothing is pending). Same as the NtCancelIoFile spec in round 1 | high | documented |
| NtDeleteFile | 0xd8 | `NTSTATUS (OBJECT_ATTRIBUTES* oa)` | Deletes the named file. | Resolve the path like NtCreateFile and delete through the VFS (the same code the FileDispositionInformation path uses). OBJECT_NAME_NOT_FOUND if missing | high | documented |
| NtSetSystemTime | 0xf9 | `NTSTATUS (const s64* new_time, s64* old_time)` | Sets the clock. | If old_time is non-null, write the current time. Return PRIVILEGE_NOT_HELD and never touch the host clock | high | documented |
| SataCdRomRecordReset | 0x2c7 | `void (void)` | — | No-op | med | clean-room |
| SvodCreateDevice | 0x2cc | unknown | Mounts a GOD/SVOD container. | UNSUCCESSFUL. Our loader mounts content itself | low | clean-room |

## Nt/Ob objects

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| NtCreateSymbolicLinkObject | 0xd6 | `NTSTATUS (u32* handle, OBJECT_ATTRIBUTES* oa, STRING* target)` | Creates `\??\X:` → device path (how titles mount extra drives). | Register through the VFS symbolic-link table the SDK already uses for game:/d:. Return a dummy handle | med | documented |
| ObTranslateSymbolicLink | 0x113 | probably `NTSTATUS (void* link_object, STRING* out)` | Returns the link target. | NOT_IMPLEMENTED | low | clean-room |
| NtCreateDirectoryObject / NtOpenDirectoryObject | 0xd0 / 0xde | `NTSTATUS (u32* handle, OBJECT_ATTRIBUTES*)` | Object-manager directory. | Create → SUCCESS with a dummy handle. Open → OBJECT_NAME_NOT_FOUND | low | documented |
| NtQueryDirectoryObject | 0xe5 | `NTSTATUS (u32 h, void* buf, u32 len, BOOLEAN single, BOOLEAN restart, u32* ctx, u32* ret_len)` | Enumerates a directory. | NO_MORE_ENTRIES, *ret_len=0 | med | documented |
| NtMakeTemporaryObject / ObMakeTemporaryObject | 0xdd / 0x10c | `NTSTATUS (u32 h)` / `void (void* obj)` | Clears the permanent flag. | SUCCESS / no-op | high | documented |
| NtQueryMutant | 0xea | 360 shape (no info class) `NTSTATUS (u32 h, MUTANT_BASIC_INFORMATION* {be s32 CurrentCount; u8 OwnedByCaller; u8 Abandoned})` | — | Mirror NtQueryEvent_entry (xboxkrnl_ob.cpp:229): read the object's state | med | documented |
| NtQuerySemaphore | 0xeb | `NTSTATUS (u32 h, {be s32 Count; be s32 Max}*)` | — | Same pattern | med | documented |
| NtQueryTimer | 0xed | `NTSTATUS (u32 h, {be s64 Remaining; u8 State}*)` | — | Same pattern | med | documented |
| NtQueryIoCompletion | 0xe9 | `NTSTATUS (u32 h, {be s32 Depth}*)` | Number of queued packets. | Queue size from the IoCompletion object | med | documented |
| ObGetWaitableObject | 0x107 | `void* (void* object)` | Returns the dispatcher object to wait on: the object itself for events and the like, &FileObject->Event for files. | Return the argument | med | documented |
| ObInsertObject | 0x108 | unknown | — | Leave (edge marks it "sketchy") | low | left |

## Mm / Ex memory

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| MmUnmapIoSpace / MmLockUnlockBufferPages / MmSplitPhysicalMemoryAllocation / MmResetLowestAvailablePages | 0xca / 0xc1 / 0xc8 / 0x38d | void | — | No-op | high | documented |
| MmPersistPhysicalMemoryAllocation | 0xc3 | `NTSTATUS (void* base, u32 size?, BOOL persist)` | Keeps memory across a title switch. | SUCCESS, no effect (no title switch) | med | clean-room |
| MmDoubleMapMemory / MmUnmapMemory | 0x1d / 0x1e | `void* (void* base, u32 size)` / `void (void* base, u32 size)` | Second virtual view of the same pages. | Leave logged. Returning the same address is a coherent "alias", but a game that expects two distinct ranges would break: decide when a caller appears | low | left |
| MmGetPoolPagesType | 0x30a | `u32 (void* addr)` | — | 0 | low | clean-room |
| MmDbgReadCheck / MmDbgWriteCheck / MmDbgReleaseAddress | 0x1ab / 0x1ac / 0x1ad | `void* (void* addr)` / … / `void (void* addr, ...)` | Debugger memory probe. | Return addr if the guest page is mapped, else 0. Release no-op | med | documented |
| MmLockAndMapSegmentArray / MmUnlockAndUnmapSegmentArray | 0xc0 / 0xc9 | — | Scatter-gather mapping. | Leave (edge implements; ideas only) | low | left |
| ExQueryPoolBlockSize | 0x13 | `u32 (void* block, BOOLEAN* quota)` | Size of a pool block. | The heap's allocation size if the SDK heap can report it, else 0 | med | documented |
| ExDebugMonitorService / ExExpansionInstall / ExExpansionCall | 0x1aa / 0x30b / 0x30c | `NTSTATUS (...)` | Debugger service; signed kernel expansions. | NOT_IMPLEMENTED | high | clean-room |

## Xex loader

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XexPcToFileHeader | 0x19c | `void* (u32 pc, LDR_DATA_TABLE_ENTRY** entry)` | xex header base of the module that contains pc. | If pc is inside the title image, return the header base (the same fake used for XexExecutableModuleHandle) and write the entry. Otherwise return 0 | med | documented (edge implements: ideas) |
| XexReserveCodeBuffer / XexCommitCodeBuffer | 0x36b / 0x36c | JIT code buffers | — | NOT_SUPPORTED. A recomp can't run generated code; the failure makes the caller choose its interpreter | high | clean-room |
| XexActivationGetNonce / SetLicense / VerifyOwnership | 0x2c1 / 0x2c2 / 0x2ca | `NTSTATUS (...)` | Marketplace licence activation. | GetNonce: zero 16 bytes, SUCCESS. SetLicense: SUCCESS. VerifyOwnership: SUCCESS (owned) | low | clean-room |
| XexGetModuleImportVersions | 0x27a | `NTSTATUS (void* module, u32* min, u32* ver)` | — | NOT_FOUND | low | clean-room |
| XexRegisterPatchDescriptor / XexStartExecutable / XexTitleHashOpen / XexTitleHash / XexTitleHashContinue / XexTitleHashClose | 0x19e / 0x1a0 / 0x34b / 0x348 / 0x34a / 0x349 | `NTSTATUS (...)` | Patching, launching, and anti-tamper image hashing. | NOT_IMPLEMENTED (Close: SUCCESS) | med | clean-room |
| XexVerifyImageHeaders | 0x1a4 | `NTSTATUS (void* header, u32 size)` | — | SUCCESS | med | clean-room |
| XexSetExecutablePrivilege | 0x2d3 | `NTSTATUS (u32 priv, BOOL enable)` | — | SUCCESS, no effect | med | clean-room |
| XexDisableVerboseDbgPrint / XexImportTraceEnable / XexSendDeferredNotifications / XexSetLastKdcTime / XexUnloadTitleModules / XexRegisterUsermodeModule / XexShimDisable / XexShimEnable / XexShimEntryDisable / XexShimEntryEnable / XexShimEntryRegister / XexShimLock | 0x2cb / 0x2cf / 0x19f / 0x2df / 0x1a3 / 0x381 / 0x33f-0x344 | void or NTSTATUS | Debug/shim housekeeping. | SUCCESS (or void), no effect | med | clean-room |
| XexTransformImageKey | 0x275 | — | — | Leave (edge implements; key material) | low | left |
| ExSetXConfigSetting | 0x18 | `NTSTATUS (u16 cat, u16 setting, void* buf, u16 size)` | Writes a system setting. | SUCCESS, not persisted (canary stubs it the same way). ExGetXConfigSetting keeps returning our fixed values | high | upstream |

## XAudio driver

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XAudioRenderDriverInitialize | 0x1f2 | `NTSTATUS (void)` | — | SUCCESS (the audio system starts with the app) | high | clean-room |
| XAudioRenderDriverLock | 0x1f6 | `void (BOOL lock)` | — | No-op | med | clean-room |
| XAudioGetRenderDriverThread | 0x1fe | `u32 (void)` | — | 0 | low | clean-room |
| XAudioGetUnderrunCount | 0x35a | `u32 (void)` | — | 0 | med | clean-room |
| XAudioIsDuckerEnabled | 0x34f | `BOOL (void)` | — | FALSE | med | clean-room |
| XAudioSetDucker{Level,Threshold,AttackTime,HoldTime,ReleaseTime} | 0x34e / 0x352 / 0x354 / 0x358 / 0x356 | `NTSTATUS (u32 or float)` | Voice-chat ducking. | SUCCESS, no effect | med | clean-room |
| XAudioSetSpeakerConfig / XAudioOverrideSpeakerConfig | 0x200 / 0x276 | `NTSTATUS (u32 config)` | — | SUCCESS (edge stores the value; ideas) | med | clean-room |
| XAudioSetVoiceCategoryVolume | 0x1f9 | `NTSTATUS (u32 category, float volume)` | — | SUCCESS. Applying the volume is optional | med | clean-room |
| XAudioBeginDigitalBypassMode / XAudioEndDigitalBypassMode / XAudioSubmitDigitalPacket | 0x1fa / 0x1fb / 0x1fc | `NTSTATUS (...)` | Dolby/DTS passthrough. | NOT_IMPLEMENTED, so titles stay on PCM (End: SUCCESS) | high | clean-room |
| XAudioSuspendRenderDriverClients | 0x2d4 | `NTSTATUS (BOOL)` | — | SUCCESS, no effect | low | clean-room |
| XAudioSetProcessFrameCallback | 0x36f | `NTSTATUS (fn, ctx)` | Per-frame callback from the render thread. | Leave logged: we'd have to call it every 5.33 ms, so wire it when a caller appears | low | left |

## Debug and dump

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| DbgBreakPointWithStatus | 0x2 | `void (u32 status)` | — | Log, continue (no debugger attached) | high | documented |
| DbgPrompt | 0x4 | `u32 (const char* prompt, char* resp, u32 len)` | Reads a line from the debugger. | Return 0 (no input), resp[0]=0 if len>0 | high | documented |
| DbgLoadImageSymbols / DbgUnLoadImageSymbols / DmPrintData | 0x1a6 / 0x1a7 / 0x378 | void | — | No-op | high | documented |
| DumpGetRawDumpInfo / DumpWriteDump | 0x5 / 0x6 | `NTSTATUS (...)` | Crash dump. | NOT_IMPLEMENTED | med | clean-room |
| DumpRegisterDedicatedDataBlock / DumpSetCollectionFacility / DumpUpdateDumpSettings / DumpXitThread | 0x33c / 0x274 / 0x32c / 0x304 | `NTSTATUS (...)` | — | SUCCESS, no effect | low | clean-room |

## Data exports not mapped yet (variables, not functions)

22 of the 35 "absent" names are already mapped in xboxkrnl_module.cpp (SetVariableMapping 0x0C…0x266). These 13 are not, so an import reads unmapped memory:

| Variable | Ord | Layout | Mac value | Conf | Origin |
|---|---|---|---|---|---|
| XboxKrnlBaseVersion | 0x157 | 8 bytes, same as XboxKrnlVersion (u16 major, minor, build, u8 qfe, u8 flags) | {2, 0, 1888, 0, 0} (the launch kernel; titles only compare ≥) | med | clean-room |
| XboxKrnlVersion4Digit | 0x345 | unknown | Leave | low | left |
| ObSymbolicLinkObjectType | 0x112 | OBJECT_TYPE, like ObDirectoryObjectType (already mapped at 0x106) | Add it next to 0x106 with pool tag "Symb" (canary builds the same block in kernel_state.cc: credited) | med | upstream |
| KiBugCheckData | 0xb5 | 5 × be u32 | zeros | med | documented |
| HalFsbInterruptCount / HalFsbResetCount | 0x25c / 0x2ab | be u32 | 0 | low | clean-room |
| VdHSIOTrainCount / VdHSIOTrainingStatus | 0x26b / 0x26d | be u32 | 0 | low | clean-room |
| UsbdBootEnumerationDoneEvent / UsbdDriverLoadRequiredEvent / StfsDeviceErrorEvent | 0x2db / 0x2f1 / 0x2dc | KEVENT (dispatcher header 0x10) | Notification events. BootEnumerationDone **signalled**, the other two not | low | clean-room |
| Nls844UnicodeCaseTable / RgcBindInfo | 0xcb / 0x26e | unknown | Leave | low | left |


## Round 2, slice 7 (2026-11-26 22:39): last krnl rows not in slice 2 (8 rows)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| RtlUnwind2 | 0x148 | void (void* target_frame, void* target_ip, EXCEPTION_RECORD*, void* return_value, CONTEXT*) | NT RtlUnwind with caller-supplied context: runs unwind handlers between the current frame and target_frame, then resumes at target_ip | same handling as our RtlUnwind (if implemented); if not, log + abort the title: a silent no-op would continue on a corrupted stack | M | documented |
| XAudioSetDuckerLevel | 0x34e | NTSTATUS (DWORD level) | system ducking of title audio under voice chat | 0, store nothing (no voice chat on Mac) | H | clean-room |
| XAudioSetDuckerThreshold | 0x352 | NTSTATUS (DWORD) | ducker | 0 | H | clean-room |
| XAudioSetDuckerAttackTime | 0x354 | NTSTATUS (DWORD ms) | ducker | 0 | H | clean-room |
| XAudioSetDuckerReleaseTime | 0x356 | NTSTATUS (DWORD ms) | ducker | 0 | H | clean-room |
| XAudioSetDuckerHoldTime | 0x358 | NTSTATUS (DWORD ms) | ducker | 0 | H | clean-room |
| XexActivationSetLicense | 0x2c2 | NTSTATUS (...) | sets the title activation licence (demo/arcade unlock) | 0, no effect; licence reads stay "full" via XamContentGetLicenseMask_entry | M | clean-room |
| XexActivationVerifyOwnership | 0x2ca | NTSTATUS (...) | checks the title is owned | 0 (owned) | M | clean-room |

Data exports: ExConsoleGameRegion 0xC, KeDebugMonitorData 0x59, KeTimeStampBundle 0xAD, KeCertMonitorData 0x266 are already mapped in xboxkrnl_module.cpp (SetVariableMapping). The 13 unmapped ones are listed in slice 2.


---

# Owner: stub-backfill-xam
## Round 2, slice 3 (2026-11-26 22:27): xam functions no game of ours imports (843 rows)

These are lower value than slice 1: no game we ship calls them. Order inside: (specified) rows first = real behaviour from canary or MS docs, then families with one rule each.

- **Failure code for unknown-convention functions: 0x80004005 (E_FAIL).** A negative HRESULT fails both ways: DWORD callers see non-zero, HRESULT callers see <0. 0x65B (X_ERROR_FUNCTION_FAILED) only fails for DWORD callers, so it is used only where the function is a documented Win32-error API.
- "zero outs" = write 0 to every non-NULL output pointer the signature has, so callers never read stack junk.
- Win32 forwarders (CreateEventA, SetEvent, GetOverlappedResult, ...) are XAM's kernel32 layer: forward to our existing Nt*_entry functions and set the thread last error on failure.
- XUIElementPropVal_* rows sit in xam_misc.cpp but are XUI: coordinate with xamui.
- XNetLogon*/XOnlinep* rows sit in xam_misc.cpp, so they are yours, not net's.

#### (specified) (243)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| CancelWaitableTimer | 0x459 | BOOL (HANDLE) | NtCancelTimer | forward | H | documented |
| CreateEventA | 0x446 | HANDLE (SECURITY_ATTRIBUTES* sa, BOOL manual, BOOL initial, const char* name) | kernel32 shape; NULL on failure + SetLastError | forward to NtCreateEvent_entry (manual?Notification:Synchronization); name -> OBJECT_ATTRIBUTES | H | documented |
| CreateMutexA | 0x422 | HANDLE (sa, BOOL initial_owner, const char* name) | kernel32 shape | forward to NtCreateMutant_entry | H | documented |
| CreateWaitableTimerA | 0x45a | HANDLE (sa, BOOL manual, const char* name) | NtCreateTimer | forward | H | documented |
| DebugBreak | 0x40f | void () | breakpoint trap | log + no-op (no debugger) | H | documented |
| DuplicateHandle | 0x45b | BOOL (HANDLE src_proc, HANDLE src, HANDLE dst_proc, HANDLE* dst, DWORD access, BOOL inherit, DWORD opts) | NtDuplicateObject on current process | forward | H | documented |
| FileTimeToLocalFileTime | 0x467 | BOOL (const FILETIME*, FILETIME*) | subtract bias | same | H | documented |
| FileTimeToSystemTime | 0x442 | BOOL (const FILETIME*, SYSTEMTIME*) | RtlTimeToTimeFields; FALSE if high bit set | same | H | documented |
| GetLocalTime | 0x444 | void (SYSTEMTIME*) | system time + time-zone bias (Mac local zone) | same | H | documented |
| GetOverlappedResult | 0x42e | BOOL (HANDLE, OVERLAPPED*, DWORD* bytes, BOOL wait) | if wait and Internal==STATUS_PENDING wait on hEvent/handle; *bytes=InternalHigh; FALSE + RtlNtStatusToDosError(Internal) on error | same | H | documented |
| GetProcessHeap | 0x7d2 | HANDLE () | process default heap handle | return a fixed non-zero sentinel accepted by our RtlAllocateHeap path | M | documented |
| GetSystemTime | 0x443 | void (SYSTEMTIME*) | KeQuerySystemTime -> RtlTimeToTimeFields | same | H | documented |
| GetTimeZoneInformation | 0x43f | DWORD (TIME_ZONE_INFORMATION*) | fills TZI from host zone; returns TIME_ZONE_ID_STANDARD(1)/DAYLIGHT(2) | fill bias from Mac, names empty; return 1/2 | H | documented |
| IsBadReadPtr | 0x465 | BOOL (const void*, UINT_PTR) | TRUE if range not readable | TRUE if outside guest mapped range, else FALSE | H | documented |
| IsBadWritePtr | 0x466 | BOOL (void*, UINT_PTR) | TRUE if range not writable | same as IsBadReadPtr | H | documented |
| LocalAlloc | 0x431 | HLOCAL (UINT flags, SIZE_T bytes) | LMEM_ZEROINIT(0x40) zeroes; NULL on failure | SystemHeapAlloc (+zero) | H | documented |
| LocalFree | 0x432 | HLOCAL (HLOCAL) | free; returns NULL on success | SystemHeapFree; NULL | H | documented |
| MultiByteToWideChar | 0x41a | int (UINT cp, DWORD flags, const char*, int, u16*, int) | Win32 conversion; cch_out==0 returns size needed | UTF-8/ANSI(=Latin-1) -> BE UTF-16 | H | documented |
| OpenMutexA | 0x423 | HANDLE (DWORD access, BOOL inherit, const char* name) | opens named mutant; NULL + ERROR_FILE_NOT_FOUND if absent | forward to NtOpenMutant if present, else NULL + SetLastError(2) | M | documented |
| QueryPerformanceCounter | 0x42f | BOOL (LARGE_INTEGER*) | KeQueryPerformanceFrequency-based counter | forward to our counter; TRUE | H | documented |
| RaiseException | 0x433 | void (DWORD code, DWORD flags, DWORD nargs, const ULONG_PTR* args) | builds EXCEPTION_RECORD, RtlRaiseException | forward to RtlRaiseException_entry (xboxkrnl_debug.cpp:129) | H | documented |
| ReleaseMutex | 0x424 | BOOL (HANDLE h) | NtReleaseMutant; FALSE + last error on failure | forward | H | documented |
| ResetEvent | 0x42b | BOOL (HANDLE h) | NtClearEvent | forward | H | documented |
| RtlAllocateHeap | 0x3fc | void* (HANDLE heap, DWORD flags, SIZE_T) | XAM-private RTL heap: alloc; HEAP_ZERO_MEMORY 0x8 | SystemHeapAlloc, zero if flag; NULL on fail | H | documented |
| RtlCompactHeap | 0x409 | SIZE_T (HANDLE, DWORD) | largest free block | return 0x100000 | M | documented |
| RtlCreateHeap | 0x3fa | HANDLE (DWORD flags, void* base, SIZE_T reserve, SIZE_T commit, void* lock, void* params) | creates private heap | return sentinel heap handle (all heaps share SystemHeap) | M | documented |
| RtlDestroyHeap | 0x3fb | HANDLE (HANDLE) | NULL on success | NULL | M | documented |
| RtlFindFirstFile | 0x3e8 | HANDLE (const char* pattern, WIN32_FIND_DATAA*) | FindFirstFile over NtQueryDirectoryFile | NtOpenFile + NtQueryDirectoryFile + XapiDirectoryInformationToFindData; INVALID_HANDLE_VALUE + last error | H | documented |
| RtlFindNextFile | 0x3e9 | BOOL (HANDLE, WIN32_FIND_DATAA*) | FindNextFile | NtQueryDirectoryFile restart=0; FALSE + ERROR_NO_MORE_FILES 18 | H | documented |
| RtlFreeHeap | 0x3ff | BOOL (HANDLE, DWORD, void*) | free | SystemHeapFree; TRUE | H | documented |
| RtlGetModuleFileName | 0x3ea | DWORD (HMODULE, char* buf, DWORD n) | path of module | copy XEX path of module from our module table; 0 on bad module | M | documented |
| RtlLockHeap | 0x405 | BOOL (HANDLE) | lock | TRUE | H | documented |
| RtlReAllocateHeap | 0x3fe | void* (HANDLE, DWORD, void*, SIZE_T) | realloc | alloc+copy+free | H | documented |
| RtlRemoveDirectory | 0x3ec | BOOL (const char* path) | RemoveDirectoryA | NtOpenFile + FileDispositionInformation | H | documented |
| RtlSetLastError | 0x3ef | void (DWORD) | same as SetLastError | same | H | documented |
| RtlSizeHeap | 0x401 | SIZE_T (HANDLE, DWORD, const void*) | block size | from SystemHeap block header; -1 if unknown | M | documented |
| RtlUniform | 0x434 | ULONG (ULONG* seed) | NT RtlUniform: Park-Miller-like LCG, seed = (seed*0x7fffffed + 0x7fffffc3) mod 0x7fffffff, returns new seed | same formula | H | documented |
| RtlUnlockHeap | 0x406 | BOOL (HANDLE) | unlock | TRUE | H | documented |
| RtlValidateHeap | 0x407 | BOOL (HANDLE, DWORD, const void*) | validate | TRUE | H | documented |
| RtlWalkHeap | 0x404 | NTSTATUS (HANDLE, RTL_HEAP_WALK_ENTRY*) | walk | STATUS_NO_MORE_ENTRIES 0x8000001A | M | documented |
| RtlZeroHeap | 0x402 | NTSTATUS (HANDLE, DWORD) | zero free blocks | STATUS_SUCCESS no-op | M | documented |
| SetEvent | 0x420 | BOOL (HANDLE h) | NtSetEvent | forward to NtSetEvent_entry | H | documented |
| SetLastError | 0x419 | void (DWORD) | sets thread last error | write KTHREAD LastWin32ErrorCode (same as RtlSetLastError) | H | documented |
| SetUnhandledExceptionFilter | 0x7d4 | LPTOP_LEVEL_EXCEPTION_FILTER (filter) | stores filter, returns previous | keep in a static, return previous | H | documented |
| SetWaitableTimer | 0x458 | BOOL (HANDLE, const LARGE_INTEGER* due, LONG period, PTIMERAPCROUTINE, void* arg, BOOL resume) | NtSetTimerEx | forward | H | documented |
| SystemTimeToFileTime | 0x441 | BOOL (const SYSTEMTIME*, FILETIME*) | RtlTimeFieldsToTime; FALSE on invalid fields | same | H | documented |
| UnhandledExceptionFilter | 0x7d3 | LONG (EXCEPTION_POINTERS*) | no debugger: EXCEPTION_CONTINUE_SEARCH(0) | log record, return 0 | H | documented |
| WideCharToMultiByte | 0x41b | int (UINT cp, DWORD flags, const u16*, int, char*, int, const char* def, BOOL* used_def) | Win32 conversion | BE UTF-16 -> UTF-8/Latin-1 | H | documented |
| XGetOverlappedResult | 0x43b | DWORD (XOVERLAPPED*, DWORD* result, BOOL wait) | XAM form: same as XamGetOverlappedResult (already implemented) -> forward | forward to XamGetOverlappedResult_entry | H | documented |
| XMemAlloc | 0x489 | void* (SIZE_T size, DWORD attrs) | XMEMALLOC attrs: alignment bits, zero flag (bit 0x40000000? see XDK XALLOC_ATTRIBUTES), physical vs heap | SystemHeapAlloc honoring alignment+zero; physical => MmAllocatePhysicalMemoryEx | M | documented |
| XMemCpy | 0x468 | void* (void* dst, const void* src, SIZE_T) | memcpy | memcpy | H | documented |
| XMemCpyStreaming | 0x469 | void* (dst, src, size) | memcpy with non-temporal stores | memcpy | H | documented |
| XMemFree | 0x48a | void (void*, DWORD attrs) | frees XMemAlloc block | matching free | M | documented |
| XMemSet | 0x438 | void* (void*, int, SIZE_T) | memset | memset | H | documented |
| XMemSize | 0x48b | SIZE_T (void*, DWORD attrs) | block size | from heap header | M | documented |
| XNotifyBroadcast | 0x28e | DWORD (DWORD id, DWORD param) | broadcast a notification to all listeners | post to our notification queue (xam_notify) like canary BroadcastNotification; return 0 | H | upstream |
| XNotifyQueueUIEx | 0x298 | DWORD (DWORD type, DWORD user, u64 areas, const u16* text, void* ctx) | queues a toast | log text, return 0 | H | documented |
| XNotifyRegisterArea | 0x28f | DWORD (DWORD area, DWORD pos) | register toast area | return 0 | M | clean-room |
| XNotifyUIGetOptions | 0x293 | DWORD (BOOL* show, BOOL* show_friends, BOOL* show_invites, BOOL* show_achievements) | reads toast prefs | write 1 to every non-NULL out; return 0 | M | clean-room |
| XNotifyUISetOptions | 0x292 | DWORD (BOOL, BOOL, BOOL, BOOL) | set toast prefs | return 0 | M | clean-room |
| XamActivateCounterMeasure | 0xaf4 | DWORD (DWORD) | anti-tamper | log, return 0, no effect | M | clean-room |
| XamAllocDevkitHeapAvailable | 0x296 | BOOL () | devkit heap | 0 | H | clean-room |
| XamAllocFreeIPTVHeap | 0x1f0 | DWORD () | IPTV | 0 | H | clean-room |
| XamAllocHeapFreeSpace | 0x1d1 | DWORD (...) | heap free | report 16 MB | L | clean-room |
| XamAllocMountIPTVHeap | 0x1ee | DWORD () | IPTV | 0x65B | H | clean-room |
| XamAllocSize | 0x1ed | SIZE_T (void*) | XamAlloc block size | from SystemHeap header | M | clean-room |
| XamAllocUnmountIPTVHeap | 0x1ef | DWORD () | IPTV | 0 | H | clean-room |
| XamAreMixedAccountsSignedIn | 0x223 | BOOL () | accounts | 0 | M | clean-room |
| XamBase64Decode | 0x4d4 | DWORD (const char* in, DWORD in_len, u8* out, DWORD* out_len) | RFC 4648 base64 decode; *out_len in/out; buffer too small -> 0x7A | same; invalid char -> 0x57 | M | documented |
| XamContentExistsOnDeviceInternal | 0x62b | BOOL (...) | exists | 0 | L | clean-room |
| XamContentGetAttributes | 0x264 | DWORD (DWORD user_index, XCONTENT_DATA*, XCONTENT_ATTRIBUTES*, ...) | content attributes | zero out; return 0x490 not found unless content exists in our store; then fill size/creation | M | clean-room |
| XamContentGetDefaultDevice | 0x284 | DWORD () | default storage | 1 (HDD dummy) | H | clean-room |
| XamContentGetDeviceSerialNumber | 0x287 | DWORD (DWORD device_id, u8* serial, ...) | device serial | zero buffer; device 1 -> 0, else 0x48F | M | clean-room |
| XamContentGetDeviceVolumePath | 0x611 | DWORD (DWORD device_id, char* path, DWORD size, BOOL backslash) | device mount path | device 1 (HDD) -> "hdd0\\" truncated to size, return 0; else 0x65B (canary) | H | upstream |
| XamContentGetLocalizedDeviceData | 0x639 | DWORD (DWORD device_id, X_CONTENT_DEVICE_DATA*) | device info | reuse our XamContentGetDeviceData_entry then localized name; unknown device -> 0x48F ERROR_DEVICE_NOT_CONNECTED (canary) | H | upstream |
| XamContentGetOnlineCreator | 0x4cf | DWORD (...) | LIVE creator | 0x65B | L | clean-room |
| XamContentIsGameInstalledToHDD | 0x60f | BOOL (DWORD title_id) | HDD install | 0 | M | clean-room |
| XamContentLaunchImageFromFileInternal | 0x257 | DWORD (const char* location, const char* xex) | launch another XEX | return 0x65B; titles relaunching themselves route via XamLoaderLaunchTitle_entry if path is ours (canary calls xeXamContentLaunchImage) | M | upstream |
| XamContentLaunchImageInternal | 0x273 | DWORD (XCONTENT_DATA_INTERNAL*, const char* xex) | launch from package | 0x65B (not supported on Mac) | M | upstream |
| XamContentLaunchImageInternalEx | 0x294 | DWORD (XCONTENT_DATA_INTERNAL*, const char* xex, DWORD flags) | same | 0x65B | M | upstream |
| XamContentOpenFileInternal | 0x278 | DWORD (...) | open file inside content | 0x65B | L | left |
| XamContentQueryLicenseInternal | 0x610 | DWORD (...) | license query | *mask=0xFFFFFFFF-style full licence like our XamContentGetLicenseMask; return 0 | M | clean-room |
| XamContentSetAttributes | 0xa2b | DWORD (...) | set | return 0 | L | clean-room |
| XamCopyFile | 0x4ff | DWORD (const char* src, const char* dst, ...) | CopyFile | open/read/write loop via our Nt*; Win32 error on failure | M | documented |
| XamDeactivateCounterMeasure | 0xaf5 | DWORD (DWORD) | anti-tamper | 0 | M | clean-room |
| XamDecompressPNGToTexture | 0x2f4 | DWORD (...) | PNG -> texture | 0x65B | L | clean-room |
| XamDeleteFile | 0x501 | DWORD (const char*) | DeleteFile | NtOpenFile + FileDispositionInformation; Win32 error on failure | M | documented |
| XamDoesOmniNeedConfiguration | 0x7d0 | BOOL () | wireless setup | 0 (canary) | H | upstream |
| XamExecutingOnBehalfOfTitle | 0x1b8 | BOOL () | system app context | 0 | M | clean-room |
| XamFirstRunExperienceShouldRun | 0x7d1 | BOOL () | OOBE | 0 (canary) | H | upstream |
| XamFormatCurrency | 0x53c | DWORD (...) | locale currency string | write "$0.00"-style from host locale; return 0 | L | clean-room |
| XamFormatMessage | 0x1e5 | DWORD (...) | FormatMessage-like | 0 chars written, return 0 | L | clean-room |
| XamFormatSystemDateString | 0x512 | DWORD (...) | date string | format host date; return 0 | L | clean-room |
| XamGetActiveCounterMeasures | 0xaf7 | DWORD (DWORD* mask) | anti-tamper | *mask=0; return 0 | M | clean-room |
| XamGetCachedGamerTag | 0x2b8 | DWORD (u64 xuid, char* buf, DWORD* len) | gamertag cache lookup | if xuid == our user XUID copy XamUserGetName text, else 0x490 ERROR_NOT_FOUND | M | clean-room |
| XamGetCachedGamerTagW | 0x2b9 | DWORD (u64 xuid, u16* buf, DWORD* len) | wide form | same, UTF-16 | M | clean-room |
| XamGetCachedTitleNameEx | 0x481 | DWORD (DWORD title_id, u16* buf, DWORD* len) | title name lookup | current title -> XEX title name; else 0x490 | M | clean-room |
| XamGetClosedCaptioningSettings | 0x52e | DWORD (void* settings) | CC settings | zero buffer; return 0 | M | clean-room |
| XamGetClosedCaptioningState | 0x52d | BOOL () | CC on/off | 0 | M | clean-room |
| XamGetConsoleFriendlyName | 0x50b | DWORD (u16* buf, DWORD* len) | console name | copy L"Xbox 360" (fits len); return 0; too small -> 0x7A ERROR_INSUFFICIENT_BUFFER with *len set | M | clean-room |
| XamGetCurrencyFormat | 0x53b | DWORD (...) | currency format | return en-US defaults | L | clean-room |
| XamGetDvrStorage | 0x518 | DWORD (DWORD* dvr, DWORD* used, DWORD* unused) | DVR quota | *dvr=*used=0, return 0 (canary) | H | upstream |
| XamGetLastActiveUserData | 0x7df | DWORD (void* data) | dash | zero out, return 0x490 | L | clean-room |
| XamGetLiveHiveValueA | 0x708 | DWORD (const char* name, char* val, DWORD size, int unk, XOVERLAPPED*) | LIVE feature hive | port canary: bad args -> E_INVALIDARG; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON, via overlapped (ERROR_IO_PENDING) if given | H | upstream |
| XamGetLiveHiveValueDuringLogonAttemptA | 0x70a | DWORD (...) | same shape | same as XamGetLiveHiveValueA | M | upstream |
| XamGetLiveHiveValueDuringLogonAttemptExA | 0x70e | DWORD (...) | same shape | same | M | upstream |
| XamGetLiveHiveValueW | 0x709 | DWORD (const u16*, u16*, DWORD, int, XOVERLAPPED*) | wide | same as A | H | upstream |
| XamGetLocaleTimeFormat | 0xb05 | DWORD (...) | time format | 0 = 12-hour per locale; return locale default | L | clean-room |
| XamGetPasscodeKeyFromVirtualKey | 0x878 | DWORD (DWORD vk) | maps pad buttons to passcode keys | return vk unchanged | L | clean-room |
| XamGetSecurityViolationsDetected | 0xaf3 | DWORD (DWORD* mask) | anti-tamper | *mask=0; return 0 | M | clean-room |
| XamGetStagingMode | 0x76f | DWORD () | LIVE staging environment | 0 (canary returns a cvar defaulting 0) | H | upstream |
| XamGetTitleGlobalStorageValue | 0x205 | DWORD (DWORD idx, u64* value) | per-title global slots | read from a static u64[N] (0 default); idx out of range -> 0x57 | M | clean-room |
| XamIsAnySecurityViolationDetected | 0xaf2 | BOOL () | anti-tamper | 0 | H | clean-room |
| XamIsBackgroundSceneInTransition | 0x3e1 | BOOL () | dash UI | 0 | M | clean-room |
| XamIsCSVDrainageSupported | 0x545 | BOOL () | LIVE wallet | 0 | M | clean-room |
| XamIsCounterMeasureActivated | 0xaf6 | BOOL (DWORD) | anti-tamper | 0 | H | clean-room |
| XamIsCurrentTitleDatacenterClient | 0xb20 | BOOL () | datacenter | 0 | H | clean-room |
| XamIsCurrentTitleDatacenterDash | 0xb44 | BOOL () | datacenter | 0 | H | clean-room |
| XamIsCurrentTitleIptv | 0x514 | BOOL () | IPTV | 0 | H | clean-room |
| XamIsDataCenterMode | 0xb46 | BOOL () | datacenter | 0 | H | clean-room |
| XamIsDvrRecording | 0x516 | BOOL () | DVR | 0 | H | clean-room |
| XamIsNatalPlaybackEnabled | 0x87b | DWORD (u32, u32) | Kinect playback | 0 (canary) | H | upstream |
| XamIsNetworkCaptivePortal | 0x538 | BOOL () | network | 0 | M | clean-room |
| XamIsNuiAutomationEnabled | 0x87a | DWORD (u32, u32) | Kinect automation | 0 (canary) | H | upstream |
| XamIsOnPrivateNetwork | 0x528 | BOOL () | network | 0 | M | clean-room |
| XamIsOptionalMediaUpdateInstalled | 0x7d5 | BOOL () | media update | 1 (avoid prompts) | L | clean-room |
| XamIsScreenSaverActive | 0xaa8 | BOOL () | screen saver | 0 | H | clean-room |
| XamIsSecurityViolationDetected | 0xaf1 | BOOL () | anti-tamper | 0 | H | clean-room |
| XamIsUserUsingMetricSystem | 0x4f1 | BOOL (DWORD user_index) | units | from host locale (Mac measurement system); default 1 | M | clean-room |
| XamLoaderGetClearCache | 0x1f2 | BOOL () | cache-clear flag | 0 | M | clean-room |
| XamLoaderGetCurrentTitleD3DVersion | 0x44c | DWORD () | D3D version | read from XEX import library version of d3d if recorded, else 0 | L | clean-room |
| XamLoaderGetGameInfo | 0x1ab | DWORD (void* info) | game info blob | zero buffer; 0 | L | clean-room |
| XamLoaderGetLogonTitle | 0x530 | DWORD () | logon title | current title id | L | clean-room |
| XamLoaderGetMediaInfo | 0x1a3 | void (DWORD* media_type, DWORD* title_id) | disc type | forward to XamLoaderGetMediaInfoEx (canary) | H | upstream |
| XamLoaderGetMediaInfoEx | 0x1e3 | void (DWORD* media_type, DWORD* title_id, DWORD* unk) | disc type | *media_type = XBOX_360_GAME_DISC enum, *title_id=0, *unk=0 for non-NULL (canary). Better: title_id = current XEX title id | H | upstream |
| XamLoaderGetPriorTitleId | 0x1be | DWORD () | previous title | 0 | M | clean-room |
| XamLoaderGetState | 0x4a7 | DWORD () | loader state | 0 (title running) | M | clean-room |
| XamLoaderIsKinectUIPreferredForLogonTitle | 0x840 | BOOL () | Kinect | 0 | H | clean-room |
| XamLoaderIsTitleTerminatePending | 0x1bc | BOOL () | exit pending | 0 | H | clean-room |
| XamLoaderLaunchTitleEx | 0x1a5 | void (const char* path, const char* dir, const char* cmdline, DWORD flags) | launch title | forward to XamLoaderLaunchTitle_entry(path, flags) | M | documented |
| XamLoaderLaunchTitleForReason | 0x83b | void (... , DWORD reason) | launch | forward to XamLoaderLaunchTitle_entry | M | clean-room |
| XamLoaderLaunchTitleOnDvd | 0x1ac | void (...) | launch | forward to XamLoaderLaunchTitle_entry | M | clean-room |
| XamLoaderRebootToDash | 0x839 | void (...) | exit to dashboard | clean game exit (same as our launch-to-dash path) | M | documented |
| XamLoaderRebootToServerDash | 0xb45 | void (...) | exit to dashboard | clean game exit | M | documented |
| XamLoaderSetClearCache | 0x1f3 | void (BOOL) | flag | no-op | M | clean-room |
| XamLoaderSetGameInfo | 0x1e4 | DWORD (const void*) | set | 0 | L | clean-room |
| XamLoaderSetSpindleSpeed | 0x1ad | DWORD (DWORD) | DVD spin | 0 | H | clean-room |
| XamLoaderShouldConfirmReboot | 0x838 | BOOL () | reboot prompt | 0 | M | clean-room |
| XamLogLocalizationEtx | 0x59f | DWORD (DWORD code, DWORD) | ETX log | 0 for 0x80300034/35 else E_NOTIMPL 0x80004001 (canary) | H | upstream |
| XamLookupCommonStringByIndex | 0x20f | const u16* (DWORD idx) | XAM string table | 0 (canary) | H | upstream |
| XamMediaVerificationClose | 0x9bc | DWORD () | disc verify | 0 (canary) | H | upstream |
| XamMediaVerificationCreate | 0x9bb | DWORD (DWORD flags) | disc verify | 0 (canary) | H | upstream |
| XamMediaVerificationFailedBlocks | 0x9be | DWORD (X_SECURITY_FAILURE_INFORMATION*) | results | if ptr: size field must equal sizeof else 0x8 ERROR_NOT_ENOUGH_MEMORY; zero counts, complete=1; return 0 (canary) | H | upstream |
| XamMediaVerificationInject | 0x9bf | DWORD (u32, u32) | disc verify | 0 (canary) | H | upstream |
| XamMoveFile | 0x500 | DWORD (const char* src, const char* dst) | MoveFile | NtSetInformationFile FileRenameInformation | M | documented |
| XamPngDecode | 0x835 | DWORD (const u8* png, DWORD size, ...) | PNG -> pixels | decode with the PNG decoder already in the SDK if any, else 0x65B | L | clean-room |
| XamPngEncode | 0x834 | DWORD (...) | pixels -> PNG | 0x65B | L | clean-room |
| XamPngEncodeEx | 0x836 | DWORD (...) | pixels -> PNG | 0x65B | L | clean-room |
| XamProfileClose | 0x238 | DWORD (const char* mount_name) | dismount profile package | return 0 (we never mount profiles as packages); canary returns 0x65B on unknown mount | H | upstream |
| XamProfileDelete | 0x233 | DWORD (u64 xuid, ...) | delete profile | 0x65B, never delete | M | clean-room |
| XamProfileGetLastSync | 0x241 | DWORD (u64 xuid, FILETIME*) | last LIVE sync | zero out; return 0 | M | clean-room |
| XamProfileGetLocalTitleCount | 0xaec | DWORD (DWORD user_index, DWORD* count) | titles on profile | *count=1 (current title); return 0 | L | clean-room |
| XamProfileRenameAccount | 0x236 | DWORD (...) | rename | 0x65B | M | clean-room |
| XamQueryLiveHiveA | 0x70c | DWORD (const char* name, char* val, DWORD size, XOVERLAPPED*) | LIVE hive query | port canary: overlapped completed with extended error 0x80151802 | H | upstream |
| XamQueryTimeZoneInformation | 0x4aa | DWORD (TIME_ZONE_INFORMATION*) | TZ | same as GetTimeZoneInformation | M | documented |
| XamReadStrings | 0x2fa | DWORD (...) | XAM string resource | 0x65B | L | clean-room |
| XamRestartTitleLoadAfterUpdate | 0x2a4 | DWORD (...) | TU flow | 0x65B | L | left |
| XamSetClosedCaptioningState | 0x52f | DWORD (BOOL) | set | return 0 | M | clean-room |
| XamSetConsoleFriendlyName | 0x50c | DWORD (const u16*) | set | return 0, ignore | M | clean-room |
| XamSetDvrStorage | 0x519 | DWORD (DWORD size, XOVERLAPPED*) | set | return 0 (canary) | H | upstream |
| XamSetInactivityTime | 0x19f | DWORD (DWORD ms) | dim timer | 0 | M | clean-room |
| XamSetInactivityTimeFromConfig | 0x1a2 | DWORD () | dim timer | 0 | M | clean-room |
| XamSetLastActiveUserData | 0x7de | DWORD (const void*) | dash | 0 | L | clean-room |
| XamSetSecurityViolationDetected | 0xaf0 | void (DWORD) | anti-tamper | log, no effect | M | clean-room |
| XamSetStagingMode | 0x76e | DWORD (DWORD) | set | return 0, ignore | M | clean-room |
| XamSetTimeZoneInformation | 0x4ab | DWORD (const TIME_ZONE_INFORMATION*) | set TZ | 0, ignore | M | clean-room |
| XamSetTitleGlobalStorageValue | 0x206 | DWORD (DWORD idx, u64 value) | write | store to same array; return 0 | M | clean-room |
| XamShutdown | 0x295 | void () | power off | clean exit | M | clean-room |
| XamTaskCancel | 0x1b2 | DWORD (HANDLE task) | cancel task | set cancel flag read by XamTaskShouldExit_entry; return 0 | M | clean-room |
| XamTaskCancelWaitAndCloseWaitTask | 0xb24 | DWORD (HANDLE) | cancel + wait + close | cancel, wait thread, XamTaskCloseHandle_entry | M | clean-room |
| XamTaskCreateQueue | 0x1ae | DWORD (DWORD, HANDLE*) | XAM task queue | *h = sentinel; return 0; tasks go to our XamTaskSchedule pool | M | clean-room |
| XamTaskCreateQueueEx | 0x7d9 | DWORD (...) | same | same | M | clean-room |
| XamTaskGetAttributes | 0x1b7 | DWORD (HANDLE, DWORD* attrs) | attrs | *attrs=0; 0 | L | clean-room |
| XamTaskGetCompletionStatus | 0xb23 | DWORD (HANDLE) | result | stored return value | M | clean-room |
| XamTaskGetCurrentTask | 0x1b6 | HANDLE () | current task handle | our task record for the calling thread, else NULL | M | clean-room |
| XamTaskGetStatus | 0x1c2 | DWORD (HANDLE) | task status | 0x3E5 (pending) while running, 0 done | M | clean-room |
| XamTaskModify | 0x1b5 | DWORD (HANDLE, DWORD) | modify | 0 | L | clean-room |
| XamTaskQueryProperty | 0x4a8 | DWORD (HANDLE, DWORD prop, void*) | property | 0x57 | L | clean-room |
| XamTaskReschedule | 0x1b0 | DWORD (HANDLE) | reschedule | 0 | L | clean-room |
| XamTaskSetCancelSubTasks | 0xb22 | DWORD (HANDLE, BOOL) | flag | 0 | M | clean-room |
| XamTaskWaitOnCompletion | 0x1b4 | DWORD (HANDLE, DWORD timeout) | wait | wait on task thread; 0x102 STATUS_TIMEOUT on timeout | M | clean-room |
| XamTerminateTitleForUpdate | 0x2a9 | DWORD (...) | TU flow | 0x65B | L | left |
| XamUniSortCmpString | 0x1e6 | int (const u16* a, const u16* b, ...) | locale sort compare | case-insensitive UTF-16 compare (<0,0,>0) | M | clean-room |
| XamUpdateGetBaseSystemVersion | 0x2a6 | DWORD () | dash build | kBaseKernelBuildVersion (same constant our XamGetSystemVersion uses) (canary) | H | upstream |
| XamUpdateGetCurrentSystemVersion | 0x2a7 | DWORD () | dash build | same (canary) | H | upstream |
| XamUserAddRecentPlayer | 0x307 | DWORD (DWORD user_index, u64 xuid, ...) | recent-players list | return 0, no effect | M | clean-room |
| XamUserAllowedToPostToSocialNetwork | 0xb3d | BOOL (DWORD user_index) | social posting | 0 | M | clean-room |
| XamUserCreateAvatarAssetEnumerator | 0x802 | DWORD (...) | enumerator | 0x65B, *handle untouched | L | clean-room |
| XamUserCreateTitlesPlayedEnumerator | 0x2f3 | DWORD (DWORD title_id, DWORD user_index, u64 xuid, DWORD start, DWORD count, DWORD* buf_size, HANDLE* h) | titles-played enumerator | port canary: validate (0x57), no profile -> 0x65B (X_ERROR_FUNCTION_FAILED); *buf_size=count*sizeof(XTITLE_PLAYED); empty enumerator via our XamEnumerate (returns ERROR_NO_MORE_FILES) | H | upstream |
| XamUserFlushLogonQueue | 0x220 | DWORD () | flush | return 0 | M | clean-room |
| XamUserGetAge | 0x4a4 | DWORD (DWORD user_index, DWORD* age_group) | age group | *age=adult (2? unknown enum); return 0x65B if no profile | L | clean-room |
| XamUserGetDeviceId | 0x492 | DWORD (DWORD user_index, DWORD* dev) | profile device | *dev = HDD dummy id 1; return 0 | M | clean-room |
| XamUserGetOnlineXUIDFromOfflineXUID | 0x4f0 | DWORD (u64 offline, u64* online) | map XUID | *online = 0; return 0x65B (not online) | M | clean-room |
| XamUserGetReportingInfo | 0x29d | DWORD (...) | LIVE reporting | 0x65B | L | left |
| XamUserGetRequestedUserIndexMask | 0x21d | DWORD () | slots requested by title | same as XamUserGetUserIndexMask | L | clean-room |
| XamUserGetUserIndexMask | 0x20d | DWORD () | bitmask of signed-in user slots | bit i set for each signed-in user from our XamUserGetSigninState_entry (user 0 only => 1) | M | clean-room |
| XamUserGetUsersMissingAvatars | 0x22c | DWORD (DWORD* mask) | mask out | *mask=0; return 0 | M | clean-room |
| XamUserGetXUIDForTFA | 0xb48 | DWORD (...) | two-factor | 0x65B | L | left |
| XamUserInvalidateProfileSetting | 0x22f | DWORD (DWORD user_index, DWORD setting_id) | cache invalidate | return 0 | M | clean-room |
| XamUserIsGuest | 0x21e | BOOL (DWORD user_index) | guest account check | return 0 (canary) | H | upstream |
| XamUserIsLogonPreviewModeEnabled | 0x61d | BOOL () | dash logon preview | 0 | M | clean-room |
| XamUserIsPartial | 0x228 | BOOL (DWORD user_index) | partial (offline-roamed) profile | 0 | M | clean-room |
| XamUserIsPartialProfile | 0xaea | BOOL (DWORD user_index) | same | 0 | M | clean-room |
| XamUserIsUnsafeProgrammingAllowed | 0x2ae | DWORD (DWORD user_index, DWORD pc_check, DWORD* result) | parental check | !result -> X_ERROR_INVALID_PARAMETER 0x57; bad index (not 0xFF, >=4) -> 0x57; *result=1; return 0 (canary) | H | upstream |
| XamUserLockLogonPreviewMode | 0x61e | void () | dash | no-op | M | clean-room |
| XamUserLookupDevice | 0x209 | DWORD (...) | profile device lookup | 0x65B | L | left |
| XamUserNuiBind | 0x868 | HRESULT (...) | Kinect bind | E_FAIL 0x80004005 | M | clean-room |
| XamUserNuiGetUserIndexForBind | 0x866 | HRESULT (DWORD* idx) | Kinect bind index | NULL -> E_INVALIDARG 0x80070057; else E_FAIL 0x80004005 (canary) | H | upstream |
| XamUserNuiIsBiometricEnabled | 0x862 | BOOL (...) | Kinect ID | 0 | M | clean-room |
| XamUserNuiUnbind | 0x86b | HRESULT (...) | Kinect unbind | E_FAIL 0x80004005 | M | clean-room |
| XamUserOverrideBindingCallbacks | 0x4b4 | DWORD (...) | system-app hook | 0 | L | left |
| XamUserOverrideDeviceBindings | 0x4b3 | DWORD (...) | system-app hook | 0 | L | left |
| XamUserOverrideGlobalState | 0x502 | DWORD (...) | system-app hook | 0 | L | left |
| XamUserOverrideUserInfo | 0x4b5 | DWORD (...) | system-app hook | 0 | L | left |
| XamUserPrefetchProfileSettings | 0x22e | DWORD (DWORD user_index, ...) | cache prefetch | return 0 | M | clean-room |
| XamUserProfileSync | 0x21f | DWORD (DWORD user_index, XOVERLAPPED*) | LIVE sync | complete overlapped with 0 if given, return 0 / ERROR_IO_PENDING 0x3E5 when overlapped | M | clean-room |
| XamUserResetSubscriptionType | 0x51e | DWORD (DWORD user_index) | LIVE | return 0 | L | clean-room |
| XamUserUnlockLogonPreviewMode | 0x61f | void () | dash | no-op | M | clean-room |
| XamUserUpdateRecentPlayer | 0x308 | DWORD (...) | same | return 0 | M | clean-room |
| XamUserValidateAvatarManifest | 0x207 | BOOL (const void* manifest) | avatar check | 0 (invalid; no avatars on Mac) | L | clean-room |
| XamValidateCountry | 0x584 | BOOL (DWORD country) | country code valid | 1 if 1..0x6D | L | clean-room |
| XamVerifyPasscode | 0x40d | DWORD (...) | parental passcode | 0x65B (no passcode set path never reached) | L | clean-room |
| XapiDirectoryInformationToFindData | 0x429 | void (FILE_DIRECTORY_INFORMATION*, WIN32_FIND_DATAA*) | copies attributes, times, sizes, name | field copy | H | documented |
| XapiFormatObjectAttributes | 0x42a | POBJECT_ATTRIBUTES (OBJECT_ATTRIBUTES*, STRING*, const char* name) | RtlInitAnsiString(name); InitializeObjectAttributes(OBJ_CASE_INSENSITIVE); returns ptr or NULL if name NULL | same | H | documented |
| lstrcatA | 0x461 | char* (char* dst, const char* src) | strcat; returns dst | same | H | documented |
| lstrcatW | 0x462 | u16* (u16* dst, const u16* src) | wcscat on BE u16; returns dst | same | H | documented |
| lstrcpyA | 0x45d | char* (char* dst, const char* src) | strcpy; returns dst | same, guest memory | H | documented |
| lstrcpyW | 0x45e | u16* (u16* dst, const u16* src) | wcscpy on big-endian u16; returns dst | same | H | documented |
| lstrcpynA | 0x45f | char* (char* dst, const char* src, int n) | copies at most n-1 chars, always NUL-terminates when n>0; returns dst | same | H | documented |
| lstrcpynW | 0x460 | u16* (u16* dst, const u16* src, int n) | as lstrcpynA on u16 | same | H | documented |
| lstrlenA | 0x463 | int (const char* s) | strlen; NULL -> 0 | same | H | documented |
| wsprintfA | 0x42c | int (char* buf, const char* fmt, ...) | Win32 wsprintf: varargs printf subset (no float), buffer max 1024; returns chars written | reuse format_core (xboxkrnl_strings.cpp:43) with guest varargs like the sprintf hook | H | documented |
| wsprintfW | 0x42d | int (u16* buf, const u16* fmt, ...) | wide wsprintf | reuse format_core wide path | H | documented |

#### System apps / dash shell (58)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| ControlPackGetCursorPosition | 0x852 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| ControlPackGetHandleManager | 0x875 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| ControlPackShouldShowCursor | 0x853 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| ControlPackSideNavControlGetNuiHandle | 0x88e | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| ControlPackSimpleCursorGetRayFromScreenPosition | 0x88d | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| ControlpackNuiCursorSetTrackingId | 0x87e | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| GamerCardCleanup | 0x3e5 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| GamerCardRegisterControls | 0x3e6 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| GamerCardStartup | 0x3e4 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| GamerCardUnregisterControls | 0x3e7 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppAllocateInterappWorkspace | 0x1fd | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppAllocateInterappWorkspaceEx | 0x4f3 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppFreeInterappWorkspace | 0x1ff | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppGetInterappWorkspace | 0x1fe | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppGetSessionId | 0x770 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppLoad | 0x244 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppLoadPass2SysApps | 0x254 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppReinitialize | 0x24d | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppReportError | 0x40b | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppRequestLoad | 0x248 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppRequestLoadEx | 0x299 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppSetTestOption | 0x40a | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppUnloadSelf | 0x245 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppUnloadStack | 0x246 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamAppUnrequestLoad | 0x249 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamBuildDynamicResourceLocator | 0x31e | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamClearTitle | 0x2f9 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamConvertEmoticons | 0xb04 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamCustomGetCurrentActions | 0xa8d | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamDeviceRemap | 0x1f1 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamEnableSystemAppInput | 0x196 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamFindHUDElementByXuiId | 0x88f | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamGetDashBackstackNodesCount | 0x7dd | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamGetDashContextEx | 0x1d3 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamGetHUDElementByAutoId | 0x88a | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamGetHUDElementByPath | 0x889 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamGetHudContext | 0x1d5 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamGetRootObj | 0x1c3 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamHudGetUserIndex | 0x3c9 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamHudSetUserIndex | 0x46a | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamLaunchAvatarEditor | 0x7db | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamLaunchURI | 0x4ac | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamLoadSysApp | 0x251 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamPushBackURI | 0x4b2 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamRegisterSysApp | 0x24b | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamReloadSysApp | 0x253 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamResolveURI | 0x4ce | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamSendMessageToLoadedApps | 0x247 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamSetCurrentTitleDash | 0x1d0 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamSetDashBackstackData | 0x7da | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamSetDashContextEx | 0x1d2 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamSetHudContext | 0x1d4 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamTestShowNuiTroubleshooterUI | 0x46c | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamUIThreadDisableFontPatching | 0x2a5 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamUIThreadEnableFontPatching | 0x2a8 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamUnloadSysApp | 0x252 | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XamUnregisterSysApp | 0x24c | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |
| XampSystemInput | 0x3dd | DWORD (...) | dash and system-app plumbing | Get* zero outs + 0x80004005 (E_FAIL); Set*/Register*/Enable* 0; Load/Launch 0x80004005 (E_FAIL) | M | left |

#### HTTP cache / XAM cache (18)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| CurlCloseCacheEntry | 0xae2 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlCreateCacheEntry | 0xadc | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlEnumerateCacheEntry | 0xae3 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlOpenCacheEntry | 0xadd | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlOpenTitleBackingFile | 0xae7 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlReadCacheEntryContent | 0xae0 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlReadCacheEntryHeaders | 0xadf | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlSetCacheEntryExpireTime | 0xade | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlWipeBackingFiles | 0xae5 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| CurlWriteCacheEntryContent | 0xae1 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheDeleteFile | 0x2ba | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheDeleteFileByString | 0x480 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheFetchFile | 0x2b3 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheFetchFileByString | 0x47f | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheIntegrityCheck | 0x2b1 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheRenameFile | 0x2bb | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheStoreFile | 0x2b2 | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |
| XamCacheStoreFileByString | 0x47e | DWORD (...) | dash cache files | 0x490 ERROR_NOT_FOUND for fetch/open/read; 0 for delete/wipe/set | M | clean-room |

#### XAM-private D3D (system UI renderer) (65)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| D3DDevice_Clear | 0x8a4 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_CreateIndexBuffer | 0x89c | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_CreatePixelShader | 0x899 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_CreateTexture | 0x89a | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_CreateVertexBuffer | 0x89b | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_CreateVertexDeclaration | 0x89d | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_CreateVertexShader | 0x898 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_DrawIndexedVertices | 0x8b4 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_DrawIndexedVerticesUP | 0x8b5 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_DrawVertices | 0x8b2 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_DrawVerticesUP | 0x8b3 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetDepthStencilSurface | 0x8d9 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_AlphaBlendEnable | 0x8bf | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_BlendOp | 0x8c2 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_CullMode | 0x8be | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_DestBlendAlpha | 0x8c1 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_ParameterCheck | 0x8ba | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_SrcBlendAlpha | 0x8c0 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_ViewportEnable | 0x8c3 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderState_ZEnable | 0x8bd | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetRenderTarget | 0x8d7 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_GetViewport | 0x8a6 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_Release | 0x8ab | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_Resolve | 0x8db | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetDepthStencilSurface | 0x8da | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetIndices | 0x8b0 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetPixelShader | 0x8ad | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetPixelShaderConstantB | 0x8dc | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetPixelShaderConstantFN | 0x8bc | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetPixelShaderConstantF_ParameterCheck | 0x8b7 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_AlphaBlendEnable | 0x8c6 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_BlendOp | 0x8c9 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_CullMode | 0x8c5 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_DestBlendAlpha | 0x8c8 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_ParameterCheck | 0x8b9 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_SrcBlendAlpha | 0x8c7 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_ViewportEnable | 0x8ca | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderState_ZEnable | 0x8c4 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetRenderTarget | 0x8d8 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetSamplerState_AddressU | 0x8cd | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetSamplerState_AddressV | 0x8ce | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetSamplerState_MagFilter | 0x8cb | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetSamplerState_MinFilter | 0x8cc | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetSamplerState_ParameterCheck | 0x8b8 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetStreamSource | 0x8b1 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetTexture | 0x8ae | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetVertexDeclaration | 0x8af | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetVertexShader | 0x8ac | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetVertexShaderConstantFN | 0x8bb | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetVertexShaderConstantF_ParameterCheck | 0x8b6 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DDevice_SetViewport | 0x8a5 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DIndexBuffer_Lock | 0x8a1 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DIndexBuffer_Unlock | 0x8a0 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DPixelShader_AddRef | 0x8d4 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DPixelShader_Release | 0x8a8 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DResource_AddRef | 0x8d2 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DResource_Release | 0x8aa | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DTexture_LockRect | 0x8a3 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DTexture_UnlockRect | 0x8a2 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DVertexBuffer_Lock | 0x89f | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DVertexBuffer_Unlock | 0x89e | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DVertexDeclaration_AddRef | 0x8d5 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DVertexDeclaration_Release | 0x8a9 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DVertexShader_AddRef | 0x8d3 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |
| D3DVertexShader_Release | 0x8a7 | varies (D3D9-style method) | XAM's own copy of D3D for its UI; games link their own D3D, never these | left: log once; void -> no-op, pointer/HRESULT -> 0 / 0x80004005 (E_FAIL) | M | left |

#### Debug / logging / PIX (30)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| DebugXamShowMessageBoxUI_Wait | 0xb3f | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| PIXAddCounter | 0x456 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| PIXBeginCapture | 0x454 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| PIXEndCapture | 0x455 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| PIXGetGPUSlot | 0x457 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XDebugError | 0x411 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XDebugWarning | 0x3f3 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XDebugWarning_ | 0x412 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamCodeCoverageFileClose | 0x822 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamCodeCoverageFileLseek | 0x823 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamCodeCoverageFileOpen | 0x821 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamCodeCoverageFileRead | 0x824 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamCodeCoverageFileWrite | 0x825 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamDataCenterLog | 0xb27 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamDataCenterLogEvent | 0xb29 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamDbgSetBreakLevel | 0x1e2 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamDbgSetOutputLevel | 0x1e1 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamDebugGetBackURI | 0x513 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamDebugGetURISchemeCount | 0x507 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamDebugGetURISchemeInfo | 0x508 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamEtxFlushLogs | 0x496 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamFlushAgraTemperatureReport | 0x858 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamPixSetDirtyCounters | 0x4ca | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamReportKinectSettingsChangedEvent | 0x85d | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamReportTLSConnect | 0x53d | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamUpdateEtxLogUpdateTaskFailure | 0x495 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamUpdateEtxLogUpdateTaskStart | 0x493 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XamUpdateEtxLogUpdateTaskSuccess | 0x494 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XnpGetXwppMemoryLogSnapshot | 0xc6 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |
| XnpGetXwppRuntimeFilter | 0xc7 | varies | diagnostics | log once; return 0 (void no-op). Code-coverage file ops -> 0x80004005 (E_FAIL) | H | clean-room |

#### Other XAM (5)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| Destroy | 0xa71 | DWORD (...) | unreversed | Is*/Does*/Should* 0; Get* zero outs + 0x80004005 (E_FAIL); else 0x80004005 (E_FAIL) | L | left |
| XamDataCenterGetDhcpOptionResponseHostnameAndPort | 0xb28 | DWORD (...) | unreversed | Is*/Does*/Should* 0; Get* zero outs + 0x80004005 (E_FAIL); else 0x80004005 (E_FAIL) | L | left |
| XamDataCenterShowForceSignInMessage | 0xb2a | DWORD (...) | unreversed | Is*/Does*/Should* 0; Get* zero outs + 0x80004005 (E_FAIL); else 0x80004005 (E_FAIL) | L | left |
| XamNotifyCreateListenerRangeInternal | 0x297 | DWORD (...) | unreversed | Is*/Does*/Should* 0; Get* zero outs + 0x80004005 (E_FAIL); else 0x80004005 (E_FAIL) | L | left |
| XamNotifyDelayUIInternal | 0x687 | DWORD (...) | unreversed | Is*/Does*/Should* 0; Get* zero outs + 0x80004005 (E_FAIL); else 0x80004005 (E_FAIL) | L | left |

#### Media-library enumerators (canary) (8)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| EnumerateMediaObjects | 0x5e5 | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |
| EnumerateMediaObjects_ | 0x5e6 | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |
| EnumerateMediaObjects_0 | 0x5ec | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |
| EnumerateMediaObjects_1 | 0x5ed | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |
| EnumerateMediaObjects_2 | 0x5f0 | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |
| Refresh_ | 0x311 | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |
| Refresh_0 | 0x312 | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |
| Refresh_1 | 0x826 | HRESULT () | unreversed | 0x80004001 E_NOTIMPL (canary) | H | upstream |

#### Hardware / misc system (29)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| GetCodecVersion | 0x3a4 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XMPRegisterCodec | 0x4b0 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XTLGetLocaleV1 | 0x5db | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamEnableOverdraw | 0x3da | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamFeatureEnableDisable | 0x203 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamFeatureEnforceImageBudget | 0x201 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamFeatureSetMask | 0x202 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamInactivityEnablePowerDown | 0x49c | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamInactivityGetInactivityInterruptTime | 0x498 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamInactivityGetLastActivityTime | 0x49a | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamInactivitySetDetectionTaskPeriod | 0x49b | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamInactivitySetInactivityInterruptTime | 0x499 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamIptvUninstall | 0x517 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamLocateTitle | 0xaeb | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamPmdIdentify | 0xaf8 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamPmdReadReport | 0xafa | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamPmdSendCommand | 0xaf9 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamRamDriveCreate | 0xa32 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamRamDriveDestroy | 0xa33 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamRegisterSMCNotification | 0xaa1 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamRegisterScreenSaverCallback | 0x82b | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamReleaseCameraPreviewStuff | 0x842 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamRenderCameraPreviewStuff | 0x843 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamSetAutomation | 0x3d4 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamSetPowerMode | 0x1c7 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamSetupCameraPreviewStuff | 0x841 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XamSetupTexture | 0x83e | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XampHeapGetCount | 0x828 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |
| XampHeapGetInfo | 0x827 | DWORD (...) | power, camera, RAM drive, feature masks | Get*/Is* zero outs, 0; Set*/Register* 0; Create/Load 0x80004005 (E_FAIL) | M | clean-room |

#### Network / LIVE services (42)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| InjectConnectionServerNotification | 0x4e1 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| OnReconnect | 0x59d | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XTestOnlineIsConnectedToLive | 0x50a | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamExecuteChallenge | 0x1c8 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamGetAdaptersCollection | 0x503 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamGetSTSTokenCache | 0x4ef | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamGetServiceEndpoint | 0x577 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamGetTLSConfig | 0x56c | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamGetXSTSTokenExpiryPeriodMS | 0x53e | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamLiveBaseConfigureInMemoryMockResponse | 0x4e0 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStatusAddAddress | 0x4f6 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStatusGetInformation | 0x4f5 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageAppLauncherLaunchIfRunning | 0x632 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageCheckOutTitle | 0x635 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageCreateCacheOnDevice | 0x616 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageDeleteCacheOnDevice | 0x617 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageDeviceHasCacheFile | 0x615 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetBackingDevice | 0x62c | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetLastSyncTime | 0x61b | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetNetworkDevice | 0x614 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetStatus | 0x618 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetTitleProperties | 0x627 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetUserLastError | 0x634 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetUserNetworkSyncTime | 0x630 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageGetUserProperties | 0x631 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageIsCheckingSyncStates | 0x62e | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageIsEnabledInLiveHive | 0x62d | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageIsSupportedContentType | 0x619 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageIsTitleExempt | 0x62a | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageIsUserInSync | 0x620 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageLockFile | 0x628 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageOnSigninChanged | 0x622 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageOnUserSyncChange | 0x637 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageSetTestMock | 0x61a | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageSetTitleProperties | 0x633 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageSetUserInSync | 0x621 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageShouldHideFromTitle | 0x636 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageSignInTestMock | 0x623 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamNetworkStorageUserNeedsToSync | 0x62f | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamRequestToken | 0x4cd | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XamWaitForNSAL | 0x4fc | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |
| XampXAuthIsLocalSocketAllowed | 0x5a0 | DWORD (...) | LIVE service plumbing | bool queries 0; else 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON with zero outs | M | clean-room |

#### XAM RTL heap (2)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| RtlAllocateHeapSlowly | 0x3fd | same as RtlAllocateHeap/RtlFreeHeap | slow path | forward to RtlAllocateHeap/RtlFreeHeap rows | H | documented |
| RtlFreeHeapSlowly | 0x400 | same as RtlAllocateHeap/RtlFreeHeap | slow path | forward to RtlAllocateHeap/RtlFreeHeap rows | H | documented |

#### XAM RTL heap debug (9)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| RtlDebugCompactHeap | 0x408 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlDebugEntry | 0x3f5 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlDebugError | 0x3f2 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlDebugExit | 0x3f6 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlDebugPrint | 0x3f1 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlDebugSetLevel | 0x413 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlDebugWalkHeap | 0x403 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlGetAttributesOnHeapAlloc | 0x3f7 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |
| RtlSetAttributesOnHeapAlloc | 0x3f8 | varies | heap debug and attributes | Get* zero outs; Debug* log and no-op; return 0 | M | clean-room |

#### SmartGlass / UPnP / PlayTo (38)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| UpnpAVServerSearchDestroy | 0xa6f | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| UpnpAVServerSearchDoWork | 0xa72 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| UpnpAVServerSearchGetNextServer | 0xa73 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| UpnpAVServerSearchInitialize | 0xa6e | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| UpnpAVServerSearchStart | 0xa70 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcEncryptDecryptTitleMessage | 0x521 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcGetInput | 0x4c7 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcGetInputWithSeek | 0x4c8 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcKeyboardApplyTextChange | 0x5fa | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcKeyboardGetInput | 0x57f | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcKeyboardGetRequiredBufferSize | 0x580 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcKeyboardRegister | 0x581 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcKeyboardUnregister | 0x582 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcKeyboardUpdateText | 0x583 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcKeyboardValidateTextChange | 0x5f9 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcLogError | 0x5fc | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcLogSessionSummary | 0x5fb | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcSetMediaState | 0x4c9 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcSetTitlePort | 0x51f | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamLrcVerifyClientId | 0x520 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerForceNotification | 0xa64 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerFormatDurationString | 0xa61 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerGetData | 0xa5a | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerGetNextResetDate | 0xa60 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerGetTimeRemaining | 0xa62 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerIsEnabled | 0xa5f | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerIsRunning | 0xa5e | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerRefreshResetDate | 0xa65 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerResume | 0xa5c | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerSetData | 0xa5b | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerSuspend | 0xa5d | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayTimerUpdateTimeRemaining | 0xa63 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayToCancelGetRequest | 0x5a2 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayToCompleteRequest | 0x5a3 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayToGetRequest | 0x5a1 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayToRegister | 0x599 | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayToReportPlaybackState | 0x59a | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |
| XamPlayToUnregister | 0x59b | DWORD (...) | companion devices and media streaming | Is* 0; Get* zero outs; else 0x80004005 (E_FAIL) | H | clean-room |

#### XAutomation (input test hooks) (5)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XAutomationpBindController | 0x3d5 | DWORD (DWORD user_index, ...) | test automation of pads | canary pattern: user_index>=4 -> 0, else 1 for bind/unbind; input inject -> 0, no effect | H | upstream |
| XAutomationpInputPress | 0x3d8 | DWORD (DWORD user_index, ...) | test automation of pads | canary pattern: user_index>=4 -> 0, else 1 for bind/unbind; input inject -> 0, no effect | H | upstream |
| XAutomationpInputSetState | 0x3d9 | DWORD (DWORD user_index, ...) | test automation of pads | canary pattern: user_index>=4 -> 0, else 1 for bind/unbind; input inject -> 0, no effect | H | upstream |
| XAutomationpInputXenonButton | 0x3d7 | DWORD (DWORD user_index, ...) | test automation of pads | canary pattern: user_index>=4 -> 0, else 1 for bind/unbind; input inject -> 0, no effect | H | upstream |
| XAutomationpUnbindController | 0x3d6 | DWORD (DWORD user_index, ...) | test automation of pads | canary pattern: user_index>=4 -> 0, else 1 for bind/unbind; input inject -> 0, no effect | H | upstream |

#### Custom gamercard actions (3)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XCustomBroadcastActionEvent | 0x1db | DWORD (...) | dash custom actions | 0, no effect | M | clean-room |
| XCustomBroadcastGamercardEvent | 0xa8c | DWORD (...) | dash custom actions | 0, no effect | M | clean-room |
| XCustomGetBannerImage | 0x1d6 | DWORD (...) | dash custom actions | 0, no effect | M | clean-room |

#### Friends (LIVE) (5)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XFriendsCreateEnumerator | 0x4ea | DWORD (...) | LIVE friends ops | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON; enumerator: no handle written | M | clean-room |
| XOnlinepFriendsAcceptRequest | 0x4e7 | DWORD (...) | LIVE friends ops | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON; enumerator: no handle written | M | clean-room |
| XOnlinepFriendsRejectRequest | 0x4e8 | DWORD (...) | LIVE friends ops | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON; enumerator: no handle written | M | clean-room |
| XOnlinepFriendsRemove | 0x4e9 | DWORD (...) | LIVE friends ops | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON; enumerator: no handle written | M | clean-room |
| XOnlinepFriendsRequest | 0x4e6 | DWORD (...) | LIVE friends ops | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON; enumerator: no handle written | M | clean-room |

#### XGraphics helpers (5)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XGGetTextureDesc | 0x8d0 | varies | XGSetTextureHeader/GetTextureDesc fill GPU fetch constants; XGOffsetResourceAddress rebases | port from our gpu texture-header code if a game ever imports; else no-op | M | documented |
| XGOffsetResourceAddress | 0x8d1 | varies | XGSetTextureHeader/GetTextureDesc fill GPU fetch constants; XGOffsetResourceAddress rebases | port from our gpu texture-header code if a game ever imports; else no-op | M | documented |
| XGSetTextureHeader | 0x8cf | varies | XGSetTextureHeader/GetTextureDesc fill GPU fetch constants; XGOffsetResourceAddress rebases | port from our gpu texture-header code if a game ever imports; else no-op | M | documented |
| XGSetTextureHeaderEx | 0x8d6 | varies | XGSetTextureHeader/GetTextureDesc fill GPU fetch constants; XGOffsetResourceAddress rebases | port from our gpu texture-header code if a game ever imports; else no-op | M | documented |
| XGetSSLCertBypassEnabled | 0x537 | varies | XGSetTextureHeader/GetTextureDesc fill GPU fetch constants; XGOffsetResourceAddress rebases | port from our gpu texture-header code if a game ever imports; else no-op | M | documented |

#### XMsg (system app messages) (3)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XMsgAcquireAsyncMessageFromOverlapped | 0x1f9 | DWORD (...) | async message plumbing between apps | 0x65B; Acquire/Release write nothing | M | clean-room |
| XMsgProcessRequest | 0x49f | DWORD (...) | async message plumbing between apps | 0x65B; Acquire/Release write nothing | M | clean-room |
| XMsgReleaseAsyncMessageToOverlapped | 0x1fa | DWORD (...) | async message plumbing between apps | 0x65B; Acquire/Release write nothing | M | clean-room |

#### XNetLogon (20)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XNetLogonClearTicketCaches | 0x13c | DWORD (...) | LIVE logon internals | set/clear: 0; task start/continue: 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetDnsString | 0x139 | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetExtendedStatus | 0x13b | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetFlowToken | 0x13f | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetLastUPnPStatus | 0x13e | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetLoggedOnUsers | 0x12d | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetNatType | 0x12e | DWORD () | NAT type 1 open/2 moderate/3 strict | 1 (open; there is no NAT for local play) | M | clean-room |
| XNetLogonGetServiceInfo | 0x132 | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetServiceNetworkID | 0x138 | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetState | 0x142 | DWORD () | LIVE logon state | 0 (not logged on) | M | clean-room |
| XNetLogonGetTicketOpt | 0x140 | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetTitleVersion | 0x137 | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonGetUserPrivileges | 0x133 | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonInitOverrideInfo | 0x13d | DWORD (..., out*) | LIVE logon internals (xnet service) | zero outputs; return 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonSetConsoleCertificate | 0x134 | DWORD (...) | LIVE logon internals | set/clear: 0; task start/continue: 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonSetTicketOpt | 0x141 | DWORD (...) | LIVE logon internals | set/clear: 0; task start/continue: 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonSetTitleID | 0x13a | DWORD (...) | LIVE logon internals | set/clear: 0; task start/continue: 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonTaskClose | 0x130 | DWORD (...) | LIVE logon internals | set/clear: 0; task start/continue: 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonTaskContinue | 0x131 | DWORD (...) | LIVE logon internals | set/clear: 0; task start/continue: 0x80004005 (E_FAIL) | M | clean-room |
| XNetLogonTaskStart | 0x12f | DWORD (...) | LIVE logon internals | set/clear: 0; task start/continue: 0x80004005 (E_FAIL) | M | clean-room |

#### XUI property values (xamui overlap) (10)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XUIElementPropVal_Clear | 0x39b | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_Construct | 0x379 | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_Destruct | 0x37a | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_SetBool | 0x398 | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_SetColorFromUint | 0x38d | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_SetFloat | 0x82d | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_SetInt | 0x82c | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_SetString | 0x37b | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUIElementPropVal_SetUint | 0x39a | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |
| XUITimeline_Run | 0x3d3 | void (XUIElementPropValue* v, ...) | XUI variant struct: Construct zeroes type, Set* writes type+value, Clear/Destruct free string | implement as tiny struct ops if XUI ever lands; until then no-op (writes nothing) | M | clean-room |

#### Profile / account / tiles (50)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamAccountRecoveryGetProgress | 0x772 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamAccountRecoveryGetSetTitleSyncTime | 0x848 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamAccountRecoveryRecoverAllProfileData | 0x771 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamAccountRecoveryRecoverTitle | 0x242 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamDestroyGameTileCache | 0x804 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamFamilyAddParentalExemptionToList | 0x452 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamFamilyGetMembers | 0x4bb | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamFamilyIsParentalValidationRequired | 0x453 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamFindOrCreateInternalPassportAccount | 0x4e5 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetAppliesTo | 0x4c0 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetCurrentDemand | 0x50f | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetCurrentSystemOnlineManifestRevision | 0x643 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetDefaultImage | 0x1c9 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetDefaultSystemImage | 0x1c5 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetErrorStringFromWebService | 0x532 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetGameRatings | 0x281 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetGamerTileKeyFromGamertag | 0x4e3 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetModernPresence | 0x534 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetModernPresenceImageUrl | 0x536 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetModernPresenceWorkspaceSize | 0x533 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetSingleModernPresence | 0x535 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetUserInMemoryWindowsLiveCreds | 0x712 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetUserNeedTFA | 0x710 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetUserPresetPresenceState | 0x215 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetUserPresetWindowsLiveCreds | 0x70f | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetUserShowMessengerFriends | 0x226 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamGetWCNConfigFile | 0x1c6 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamInitializeGameTileCache | 0x803 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamMarkInternalAccountTrustedOnConsole | 0x4fd | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamPrepareGamerTiles | 0x2f8 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileControlPec | 0x243 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileGetCachedWindowsLiveEmail | 0x51d | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileIsSaveWindowsLiveCredsEnabled | 0x23e | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileLoadWindowsLiveCredentials | 0x23d | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileRecoverTitle | 0x23b | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileSaveAccountInfo | 0x239 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileSaveWindowsLiveCredentials | 0x23c | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileSetCachedWindowsLiveEmail | 0x51c | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamProfileSetSaveWindowsLiveCredsEnabled | 0x23f | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamReadGameTileImage | 0x805 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamReadImage | 0x2f2 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamReadTileToTextureEx | 0x2fd | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamSetProfileReadTestHook | 0x240 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamSetUserNeedTFA | 0x711 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamSetUserPresetPresenceState | 0x214 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamSetUserPresetWindowsLiveCreds | 0x70b | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamSetUserShowMessengerFriends | 0x225 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamShouldThrottleAccountInfoCall | 0x806 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamWriteGamerTileEx | 0x2fb | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |
| XamWriteTile | 0x2f1 | DWORD (...) | account management, Windows Live creds, gamer tiles, presence | Get*: zero outs, return 0x490 ERROR_NOT_FOUND; Set*/Write*: 0, no effect; Is*: 0 | M | clean-room |

#### Marketplace / download (19)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamAskUserForCSVDrainagePermission | 0x544 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XamDownloadInSingleItemMode | 0x9e3 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XamDownloadMarketplaceStoresList | 0x76c | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XamDownloadSingleItem | 0x9e2 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XamGetStoreFront | 0x76d | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XamGetUserBalance | 0x53f | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XamMarketplaceAcquireFreeContent | 0x52c | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XampCallXAccountTransitionStoredValuePointsToCurrency | 0x541 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XampSetMockCallXAccountTransitionStoredValuePointsToCurrency | 0x542 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfCacheItem | 0x654 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfCancelRequest | 0x657 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfGetExpectedDownloadSize | 0x652 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfGetItem | 0x653 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfInitialize | 0x650 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfLaunchNewImageFromCache | 0x659 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfLoadXex | 0x656 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfLoadXexFromCache | 0x655 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfResumeDelayedItem | 0x658 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |
| XdfShutdown | 0x651 | DWORD (...) | LIVE marketplace | 0x80151802 X_ONLINE_E_LOGON_NOT_LOGGED_ON (zero outs) | M | clean-room |

#### Background downloads (33)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamBackgroundDownloadBindItems | 0x9d6 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadCacheLegacyMappingInfo | 0x9de | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadClearItems | 0x9c8 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadDoFail | 0x9e1 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetActiveItem | 0x9c6 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetForegroundPriority | 0x9cd | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetItems | 0x9c7 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetLegacyId | 0x9e0 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetLegacyMappingInfo | 0x9df | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetMode | 0x9d9 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetPollingActive | 0x9d8 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadGetUnexpectedChangeCount | 0x9da | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadHistoryGetItem | 0x9d0 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadIsEnabled | 0x9c5 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadIsItemForThisConsole | 0x9db | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemAdd | 0x9c9 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemGetHistoryStatusEx | 0x9d5 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemGetStatusAsync | 0x9d3 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemGetStatusEx | 0x9d4 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemMakeFirst | 0x9cb | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemModify | 0x9dd | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemRemove | 0x9ca | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemSetHistoryStatus | 0x9d2 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadItemToContentData | 0x9ce | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadNetworkStorageEnable | 0x4d1 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadNetworkStorageGetProgress | 0x4fe | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadNetworkStorageIsEnabled | 0x4d2 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadNetworkStorageIsRunning | 0x4eb | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadNetworkStorageOnContentChange | 0x4df | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadNetworkStorageRegisterChangeCallback | 0x4e4 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadSelectDevice | 0x9dc | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadSetForegroundPriority | 0x9cc | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |
| XamBackgroundDownloadSetPollingActive | 0x9d7 | DWORD (...) | background download queue | Is*/Get* bools 0 with zeroed outs; others 0x80004005 (E_FAIL) | M | clean-room |

#### Demand update (13)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamBeginDemand | 0x531 | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XamCompleteDemand | 0x510 | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XamDemand | 0x511 | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateCheckOnlineManifestChanged | 0x65b | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateGetAttributes | 0x649 | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateGetExtendedAttributes | 0x64a | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateGetInstance | 0x64b | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateGetManifestLocalPath | 0x64e | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateIsRefreshTestFlagSet | 0x64d | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateRefreshManifest | 0x64f | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateRefreshManifestDuringLogon | 0x65a | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateRunCacheCleaner | 0x65c | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |
| XampDemandUpdateSetRefreshTestFlags | 0x64c | DWORD (...) | on-demand system update | 0x80004005 (E_FAIL); Is* 0 | M | clean-room |

#### Certificates (7)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamCertDecode | 0x4d5 | DWORD (...) | cert decode/verify | 0x65B / FALSE (never trust) | M | clean-room |
| XamCertDecodeRsaPublicKey | 0x4d6 | DWORD (...) | cert decode/verify | 0x65B / FALSE (never trust) | M | clean-room |
| XamCertGetSerialNumber | 0x4ec | DWORD (...) | cert decode/verify | 0x65B / FALSE (never trust) | M | clean-room |
| XamCertValidateStruct | 0x4d7 | DWORD (...) | cert decode/verify | 0x65B / FALSE (never trust) | M | clean-room |
| XamDevAuthSetFault | 0x1c4 | DWORD (...) | cert decode/verify | 0x65B / FALSE (never trust) | M | clean-room |
| XamDevAuthSetFaultEx | 0x2af | DWORD (...) | cert decode/verify | 0x65B / FALSE (never trust) | M | clean-room |
| XamVerifyXSignerSignature | 0xb4a | DWORD (...) | cert decode/verify | 0x65B / FALSE (never trust) | M | clean-room |

#### Content packages (internal) (19)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamContentAddCacheDevice | 0xaee | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentClosePackageFile | 0x27e | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentCopyInternal | 0x26c | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentCreateAndMountPackage | 0x27a | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentDeviceCheckUpdates | 0x612 | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentDismountAndClosePackage | 0x275 | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentDuplicateFileHandle | 0x27f | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentFlushPackage | 0x27d | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentGetHeaderInternal | 0x613 | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentGetMountedPackageByRootName | 0x288 | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentInstallInternal | 0x285 | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentLockUnlockPackageHeaders | 0x26b | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentMountInstalledGame | 0x60e | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentMountPackage | 0x27c | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentMoveInternal | 0x26d | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentOpenPackageFile | 0x27b | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentRemoveCacheDevice | 0xaed | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentSetMediaMetaDataInternal | 0x286 | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |
| XamContentWritePackageHeader | 0x274 | DWORD (...) | STFS package mount/flush/header internals | 0x80004005 (E_FAIL) (no STFS packages on Mac); Close/Flush/Dismount 0 | M | clean-room |

#### XAM D3D helpers (7)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamD3DResourceAddRef | 0x84e | varies | system-UI rendering helpers | left: return 0x80004005 (E_FAIL) / no-op | M | left |
| XamD3DResourceDescriptorAddRef | 0x84c | varies | system-UI rendering helpers | left: return 0x80004005 (E_FAIL) / no-op | M | left |
| XamD3DResourceDescriptorCreate | 0x84b | varies | system-UI rendering helpers | left: return 0x80004005 (E_FAIL) / no-op | M | left |
| XamD3DResourceDescriptorRelease | 0x84d | varies | system-UI rendering helpers | left: return 0x80004005 (E_FAIL) / no-op | M | left |
| XamD3DResourceIsBusy | 0x850 | varies | system-UI rendering helpers | left: return 0x80004005 (E_FAIL) / no-op | M | left |
| XamD3DResourceRelease | 0x851 | varies | system-UI rendering helpers | left: return 0x80004005 (E_FAIL) / no-op | M | left |
| XamD3DResourceSet | 0x84f | varies | system-UI rendering helpers | left: return 0x80004005 (E_FAIL) / no-op | M | left |

#### Fitness (23)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamFitnessAddBodyProfileRecord | 0x4ba | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessAddFitnessEvent | 0x4c6 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessClearAll | 0x4fa | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessClearBodyProfileRecords | 0x4c1 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessContainsFitnessData | 0x5a7 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessConvertByteMetToFloatMet | 0x4d8 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessConvertFloatMetToByteMet | 0x4e2 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessCreateFitnessEventEnumerator | 0x4cb | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetAllBodyProfileRecords | 0x4c3 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetAllTitleSummaries | 0x4c4 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetCurrentBodyProfileRecord | 0x4c2 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetOverallSummary | 0x4c5 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetPrivacySettings | 0x4fb | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetSuggestedPrivacySettings | 0x524 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetSyncStatus | 0x522 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetTitleSummaries | 0x5a4 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessGetTitleSummary | 0x5a5 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessInitialize | 0x4cc | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessInitializeForOneUser | 0x523 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessMsgTimeToSystemTime | 0x4da | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessSystemTimeToMsgTime | 0x4db | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XamFitnessUnInitialize | 0x4de | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |
| XampFitnessLetFireAndForgetsCatchUpInternal | 0x525 | DWORD (...) | Fitness hub | Is* 0; else 0x80004005 (E_FAIL) | H | clean-room |

#### XTweak / XLFS (16)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamGetXTweakManager | 0x908 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXgiBlobTrackerSetMockInfo | 0x4d9 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXlfsInitializeUploadQueueWithTestHooks | 0x487 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXlfsNotifyContentDeletion | 0x488 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerDecrement | 0x901 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerDeleteDataFile | 0x905 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerGetDataFilePath | 0x904 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerGetId | 0x8fd | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerGetValue | 0x8fe | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerGetVariableCount | 0x8fc | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerIncrement | 0x900 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerLoad | 0x907 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerResetAll | 0x903 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerResetValue | 0x902 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerSave | 0x906 | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |
| XamXtwManagerSetValue | 0x8ff | DWORD (...) | LIVE config tweaks | Get* 0 with zero outs (no tweaks); else 0 | M | clean-room |

#### Telemetry (15)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamInstrumentationDebugConfig | 0xaac | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamInstrumentationGetSourceConfig | 0xaab | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamInstrumentationLogEvent | 0xaa0 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamInstrumentationLogEventEx | 0xaaa | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationCreateReport | 0xb2c | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationCreateSampledReport | 0xb32 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationDestroyReport | 0xb31 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationGetURL | 0xb2f | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationGetURLEx | 0xb35 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationSendReport | 0xb30 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationSetUserVar | 0xb2d | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XamWebInstrumentationSetUserVarNoEscape | 0xb2e | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XampSetOmnitureCallbackFunction | 0xb36 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XampSetSamplingRandomValue | 0xb33 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |
| XampWebInstrumentationSetProfileCounts | 0xb34 | DWORD (...) | usage telemetry to LIVE | 0, drop the event; URL getters -> 0x80004005 (E_FAIL) | H | clean-room |

#### Offline timer (kiosk) (11)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamOfflineTimerForceQuery | 0x5d8 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerGetContractData | 0x596 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerGetData | 0x598 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerGetTimeRemaining | 0x595 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerInitialize | 0x597 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerIsEnabled | 0x594 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerIsRunning | 0x593 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerResume | 0x591 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerSetData | 0x590 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerShutdown | 0x5a6 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |
| XamOfflineTimerSuspend | 0x592 | DWORD (...) | kiosk play timer | IsEnabled/IsRunning 0; Get* zero outs return 0; else 0 | M | clean-room |

#### Package manager (9)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamPackageManagerDeleteExtendedPartition | 0x644 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerFindPackageContainingIndexedXEX | 0x640 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerGetAuthoritativeManifestVersion | 0x642 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerGetExperienceMode | 0x646 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerGetFeatureRequiresUpdateStrings | 0x647 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerGetFilePathW | 0x50e | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerGetFileSize | 0x648 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerHasExtendedPartition | 0x645 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |
| XamPackageManagerReinitialize | 0x641 | DWORD (...) | system package manager | Has* 0; Get* 0x80004005 (E_FAIL) with zero outs; else 0x80004005 (E_FAIL) | M | clean-room |

#### Reminders (7)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamReminderClearCache | 0x57e | DWORD (...) | dash reminders | GetItems/GetNextItem 0x490 (none); others 0 | M | clean-room |
| XamReminderClearItems | 0x579 | DWORD (...) | dash reminders | GetItems/GetNextItem 0x490 (none); others 0 | M | clean-room |
| XamReminderGetItems | 0x578 | DWORD (...) | dash reminders | GetItems/GetNextItem 0x490 (none); others 0 | M | clean-room |
| XamReminderGetModifiedTime | 0x57d | DWORD (...) | dash reminders | GetItems/GetNextItem 0x490 (none); others 0 | M | clean-room |
| XamReminderGetNextItem | 0x57c | DWORD (...) | dash reminders | GetItems/GetNextItem 0x490 (none); others 0 | M | clean-room |
| XamReminderItemAdd | 0x57a | DWORD (...) | dash reminders | GetItems/GetNextItem 0x490 (none); others 0 | M | clean-room |
| XamReminderItemRemove | 0x57b | DWORD (...) | dash reminders | GetItems/GetNextItem 0x490 (none); others 0 | M | clean-room |

#### System update (14)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamResumeUpdaterUI | 0x6a6 | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamSwapCancel | 0xa2a | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamSystemUpdateInstallLocal | 0x2aa | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamSystemUpdaterLogon | 0x22b | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateAllocateExtenderBuffer | 0x2a3 | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateAttachExtenderInstance | 0x2a2 | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateChainPass3FromPass2 | 0x2ab | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateFinish | 0x2a1 | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateGetChainMarker | 0x49d | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateGetData | 0x2b0 | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateGetExtenderInstance | 0x2a0 | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateGetProgress | 0x29f | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateGetTitleUpdateSizeThreshold | 0x685 | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |
| XamUpdateStart | 0x29e | DWORD (...) | system/title update flow | 0x80004005 (E_FAIL); GetProgress zero outs | M | clean-room |

#### Kiosk (2)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XampKioskIsSimulationMode | 0x504 | BOOL () | kiosk mode | 0 | H | clean-room |
| XampKioskSetTestMock | 0x4f4 | BOOL () | kiosk mode | 0 | H | clean-room |


## Round 2, addendum (2026-11-26 22:39): xam exports with no stub at all (3 rows)

| Function | Ord | Kind | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamDbgPrint | 0x1e0 | function: void (DWORD level, const char* fmt, ...) | XAM debug print | add an export: format with format_core (xboxkrnl_strings.cpp:43) and log at debug level | H | documented |
| XamSwapDiscPatchAddress | 0xa29 | variable | disc-swap patch pointer used by XAM itself | map a zeroed u32 (SetVariableMapping pattern from xboxkrnl_module.cpp) | M | clean-room |
| g_XuiAutomation | 0x3db | variable | XUI automation global | map a zeroed u32 | M | clean-room |


---

# Owner: stub-backfill-xamui
## Round 2, slice 4 (2026-11-26 22:30): xamui functions no game of ours imports (363 rows)

- Failure code where the convention is unknown or HRESULT: 0x80004005 (E_FAIL); it fails for both DWORD and HRESULT callers. 0x65B only fails DWORD callers.
- XamShow*UI: there is no Guide on Mac. Complete the overlapped with ERROR_CANCELLED (0x4C7) through the existing xeXamDispatchHeadless, never return 0 synchronously (the caller would read result fields we never wrote).
- XUI (Xui*): we have no XUI runtime. Titles that host XUI themselves (not BO2/MW/Forza) would need one; that is a feature, not a stub fix. All rows are `left` with a deliberate failure.
- XUIElementPropVal_* rows live in xam_misc.cpp (xam owns them; spec is in the xam slice).

#### (specified) (57)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XGetVideoFlags | 0x3cf | DWORD () | XC_VIDEO_FLAGS bits (widescreen 0x1, HDTV 720p 0x2, 1080i 0x4, 480p 0x8, PAL60 0x40) | 0x0F (widescreen + all HD modes); keep consistent with XGetVideoMode_entry (xam_video.cpp:25) | M | documented |
| XGetVideoStandard | 0x3d0 | DWORD () | video standard: 1 NTSC-M, 2 NTSC-J, 3 PAL-I | 1 (NTSC-M) | H | documented |
| XamEnableNatalPlayback | 0x879 | DWORD (BOOL) | Kinect playback | 0 | H | clean-room |
| XamEnableNuiAutomation | 0x876 | DWORD (BOOL) | Kinect automation | 0 | H | clean-room |
| XamInputControl | 0x3de | DWORD (...) | pad control | 0 | L | clean-room |
| XamInputEnableAutobind | 0x194 | DWORD (BOOL) | pad autobind | 0 | M | clean-room |
| XamInputGetDeviceStats | 0x197 | DWORD (DWORD user_index, void* stats) | pad stats | zero struct; user 0 -> 0, else 0x48F ERROR_DEVICE_NOT_CONNECTED | M | clean-room |
| XamInputGetFailedConnectionOrBind | 0x526 | DWORD (...) | pad bind errors | 0 (none) | M | clean-room |
| XamInputGetKeyLocks | 0x1c1 | DWORD (DWORD* locks) | caps/num/scroll lock state | *locks=0; return 0 | M | clean-room |
| XamInputGetKeystrokeHud | 0x199 | DWORD (DWORD user_index, DWORD flags, X_INPUT_KEYSTROKE*) | keystrokes for the Guide HUD | 0x10D2 ERROR_EMPTY (no keystrokes); zero the struct | M | clean-room |
| XamInputGetKeystrokeHudEx | 0x19d | DWORD (DWORD* user_index, DWORD flags, X_INPUT_KEYSTROKE*) | Ex form | same | M | clean-room |
| XamInputGetUserVibrationLevel | 0x1ba | DWORD (DWORD user_index, DWORD* level) | profile vibration pref | *level = 3 (full); return 0 | M | clean-room |
| XamInputResetLayoutKeyboard | 0x19c | DWORD () | reset | 0 | M | clean-room |
| XamInputSendStayAliveRequest | 0x1b9 | DWORD (DWORD user_index) | keep wireless pad awake | 0 | H | clean-room |
| XamInputSendXenonButtonPress | 0x506 | DWORD (DWORD user_index) | fake Guide press | 0, no effect | M | clean-room |
| XamInputSetKeyLocks | 0x1c0 | DWORD (DWORD) | set | 0 | M | clean-room |
| XamInputSetKeyboardTranslationHud | 0x19e | DWORD (...) | HUD | 0 | M | clean-room |
| XamInputSetLayoutKeyboard | 0x19a | DWORD (DWORD layout) | chatpad layout | 0 | M | clean-room |
| XamInputSetMinMaxAuthDelay | 0x529 | DWORD (DWORD, DWORD) | auth delay | 0 | M | clean-room |
| XamInputSetTextMessengerIndicator | 0x1bd | DWORD (DWORD, BOOL) | chatpad LED | 0 | H | clean-room |
| XamInputToggleKeyLocks | 0x19b | DWORD (DWORD) | toggle | 0 | M | clean-room |
| XamIsGuideDisabled | 0x540 | BOOL () | Guide blocked | 0 | H | clean-room |
| XamIsMessageBoxActive | 0x3e0 | BOOL () | a XAM message box is open | use the same open flag XamIsUIActive_entry (xam_ui.cpp:218) reads | M | clean-room |
| XamIsSysUiInvokedByTitle | 0x2eb | BOOL () | sys UI opened by title | 0 unless our dialog dispatcher is showing one | M | clean-room |
| XamIsSysUiInvokedByXenonButton | 0x2ea | BOOL () | sys UI opened by Guide | 0 | H | clean-room |
| XamIsUIThread | 0x505 | BOOL () | caller is XAM UI thread | 0 (games never run on it) | H | clean-room |
| XamKinectGetHardwareType | 0x8e3 | DWORD () | Kinect model | 0 (none) | H | clean-room |
| XamLoadExtraAVCodecs2 | 0x7e3 | DWORD () | loads media codecs (WMA/H.264) for dash video | 0 (Mac decodes natively) | M | clean-room |
| XamNavigate | 0x24a | DWORD (...) | dash navigation | 0x65B | M | clean-room |
| XamNavigateBack | 0x4b1 | DWORD (...) | dash navigation | 0x65B | M | clean-room |
| XamNuiCameraGetTiltControllerType | 0x86f | DWORD () | tilt motor type | 0 (canary returns kinect_initialized, false here) | H | upstream |
| XamNuiCameraSetFlags | 0x864 | HRESULT (u64, DWORD) | camera flags | 0x80004005 E_FAIL (canary: no Kinect path) | H | upstream |
| XamNuiGetDepthCalibration | 0x860 | DWORD (...) | depth calibration | 0xD0000034 (STATUS_NO_SUCH_FILE 0xC0000034 with facility-NT bit 0x10000000) (canary) | H | upstream |
| XamNuiIdentityAbort | 0x897 | HRESULT (DWORD) | identity | 0x80004005 E_FAIL (canary) | H | upstream |
| XamNuiIdentityEnrollForSignIn | 0x872 | HRESULT (DWORD, u64, ...) | identity | 0x80004005 E_FAIL (canary) | H | upstream |
| XamNuiIsChatMicEnabled | 0x85f | BOOL () | Kinect chat mic | 0 (canary) | H | upstream |
| XamNuiPlayerEngagementUpdate | 0x892 | void (...) | engagement | no-op (canary) | H | upstream |
| XamNuiSkeletonGetBestSkeletonIndex | 0x893 | u64 (int) | skeleton | 0xFFFFFFFFFFFFFFFF (canary) | H | upstream |
| XamOverrideHudOpenType | 0x3c1 | DWORD (DWORD) | Guide open style | 0 | M | clean-room |
| XamShowAndWaitForMessageBoxEx | 0x539 | DWORD (same args as XamShowMessageBoxUIEx, no overlapped) | synchronous message box | call XamShowMessageBoxUI_entry with overlapped=NULL path (blocking) and return its result | M | clean-room |
| XamShowMessageBox | 0x2e9 | DWORD (DWORD user_index, const u16* title, const u16* text, DWORD n_buttons, const u16** buttons, DWORD focus, DWORD flags, MESSAGEBOX_RESULT*, XOVERLAPPED*) | older message box export | forward to XamShowMessageBoxUI_entry (xam_ui.cpp:279) | M | documented |
| XamShowNuiDirtyDiscErrorUI | 0x471 | void (DWORD user_index) | Kinect form of dirty-disc error | forward to XamShowDirtyDiscErrorUI_entry (xam_ui.cpp:530) (canary also aliases) | H | upstream |
| XamSysUiDisableAutoClose | 0x2ed | void (BOOL) | keep sys UI open | no-op | H | clean-room |
| XamUnloadExtraAVCodecs2 | 0x7e4 | DWORD () | unload | 0 | M | clean-room |
| XuiAlloc | 0x369 | void* (SIZE_T) | XUI heap alloc | SystemHeapAlloc | H | clean-room |
| XuiCopyString | 0x36e | HRESULT (u16** dst, const u16* src) | duplicates string with XuiAlloc | XuiAlloc + copy; E_OUTOFMEMORY 0x8007000E | H | clean-room |
| XuiDefault_EmptyString | 0x36c | data or const u16* () | XUI default | pointer to a guest u16 0 | M | clean-room |
| XuiDefault_False | 0x29c | data or BOOL () | XUI default | 0 | M | clean-room |
| XuiDefault_IntegerZero | 0x36d | data or int () | XUI default | 0 | M | clean-room |
| XuiDefault_True | 0x36b | data or BOOL () | exported XUI default value | if data export: map a u32 = 1; if function: return 1 | M | clean-room |
| XuiFree | 0x36a | void (void*) | free | SystemHeapFree | H | clean-room |
| XuiFreeStringTable | 0x33b | void (HXUISTRINGTABLE) | free a string table | free our table object | M | clean-room |
| XuiHandleIsValid | 0x368 | BOOL (HXUIOBJ) | handle check | 0 (no XUI objects exist) | M | clean-room |
| XuiLoadStringTableFromFile | 0x342 | HRESULT (const u16* path, HXUISTRINGTABLE*) | load .xus string table | parse XUIS file: header 'XUIS', u16 count, then pairs of length-prefixed BE UTF-16 id/value; *h = table | M | clean-room |
| XuiLookupStringTable | 0x344 | const u16* (HXUISTRINGTABLE, const u16* id) | id -> value | linear search; NULL if missing | M | clean-room |
| XuiLookupStringTableByIndex | 0x397 | const u16* (HXUISTRINGTABLE, DWORD idx) | idx -> value | bounds-checked; NULL if out of range | M | clean-room |
| XuiRealloc | 0x36f | void* (void*, SIZE_T) | realloc | alloc/copy/free | H | clean-room |

#### Avatars (canary stubs) (22)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamAvatarBeginEnumAssets | 0x5e8 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarEndEnumAssets | 0x5e9 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarEnumAssets | 0x5ea | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGenerateMipMaps | 0x5e2 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetAssetBinary | 0x5f5 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetAssetIcon | 0x5f3 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetAssets | 0x5e1 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetAssetsResultSize | 0x5e0 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetInstrumentation | 0x5f2 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetManifestLocalUser | 0x5de | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetManifestsByXuid | 0x5df | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetMetadataRandom | 0x5eb | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetMetadataSignedOutProfile | 0x5ef | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarGetMetadataSignedOutProfileCount | 0x5ee | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarLoadAnimation | 0x5e7 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarManifestGetBodyType | 0x5f1 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarReinstallAwardedAsset | 0x5f6 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarSetCustomAsset | 0x5e3 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarSetManifest | 0x5e4 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarSetMocks | 0x5f8 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarShutdown | 0x5dd | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |
| XamAvatarWearNow | 0x5f4 | DWORD/HRESULT (...) | avatar assets | port canary (xam_avatar.cc, kStub): async calls complete the overlapped with success and return 0x3E5 ERROR_IO_PENDING (0 without overlapped); XamAvatarEnumAssets 0x80070012 X_E_NO_MORE_FILES; GetInstrumentation 1; ManifestGetBodyType 1 (Male); ReinstallAwardedAsset/SetCustomAsset 0; GetManifestLocalUser/SetManifest validate args (0x57) and 0x65B on no profile; outputs zeroed | H | upstream |

#### Kinect (NUI) (26)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamNatalDeviceAudioCalibrate | 0x859 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiCameraAdjustTilt | 0x896 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiCameraElevationAutoTilt | 0x882 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiCameraElevationReverseAutoTilt | 0x88c | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiCameraElevationSetCallback | 0x884 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiEnableChatMic | 0x85e | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiGetCameraIntrinsics | 0x8e0 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiGetFanRate | 0x8e1 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiGetLoadedDepthCalibration | 0x8de | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiGetSupportString | 0x8e2 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiGetSystemGestureControl | 0x877 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiGetTrueColorInfo | 0x8df | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiHudEnableInputFilter | 0x87d | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiHudGetEngagedEnrollmentIndex | 0x51b | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiHudInterpretFrame | 0x87c | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiIdentityGetColorTexture | 0x85c | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiIdentityGetEnrollmentInfo | 0x85a | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiIdentityGetQualityFlags | 0x871 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiIdentityGetQualityFlagsMessage | 0x86c | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiIdentityIdentifyWithBiometric | 0x874 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiIdentityUnenroll | 0x85b | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiNatalCameraUpdateComplete | 0x887 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiNatalCameraUpdateStarting | 0x886 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiSetForceDeviceOff | 0x891 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiSkeletonScoreUpdate | 0x894 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |
| XamNuiStoreDepthCalibration | 0x861 | DWORD/HRESULT (...) | Kinect camera, identity, skeleton | no Kinect: Is*/Get* bools 0 with zero outs; HRESULT-returning -> 0x80004005 (E_FAIL); Set*/Enable* 0 | H | clean-room |

#### XamShow*UI (system dialogs) (77)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamShowAchievementDetailsUI | 0x2e0 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowAchievementsUIEx | 0x3c2 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowAvatarAwardGamesUI | 0x3c7 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowAvatarAwardsUI | 0x3c6 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowAvatarMiniCreatorUI | 0x6a4 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowBadDiscErrorUI | 0x9c0 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowBeaconsUI | 0xb39 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowBrandedKeyboardUI | 0x4d0 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowChangeGamerTileUI | 0x2e2 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowComplaintUI | 0x2d3 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowCsvTransitionUI | 0x543 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowDirectAcquireUI | 0x6a7 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowFirstRunWelcomeUI | 0x7d8 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowFitnessBodyProfileUI | 0x4b9 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowFitnessClearUI | 0x4f9 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowFitnessWarnAboutPrivacyUI | 0x4dc | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowFitnessWarnAboutTimeUI | 0x4dd | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowFofUI | 0x624 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowFriendsUIp | 0x2d2 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowGamerCardUIForXUIDp | 0x303 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowGamesUI | 0x2d0 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowGenericOnlineAppUI | 0xb3c | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowGraduateUserUI | 0x302 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowGuideUI | 0x304 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowJoinPartyUI | 0x3bf | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowJoinSessionByIdInProgressUI | 0x313 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowJoinSessionInProgressUI | 0x301 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowKeyboardUIMessenger | 0x2ff | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowLiveSignupUI | 0x2d1 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowLiveUpsellUI | 0x2d7 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowLiveUpsellUIEx | 0x300 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowMarketplaceGetOrderReceipts | 0xb3b | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowMarketplacePurchaseOrderUI | 0xb3a | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowMarketplacePurchaseOrderUIEx | 0xb3e | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowMessagesUIEx | 0x2df | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowMessengerUI | 0x2fe | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNetworkStorageSyncUI | 0x61c | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiAchievementsUI | 0x46e | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiCommunitySessionsUI | 0x46f | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiControllerRequiredUI | 0x47b | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiFriendRequestUI | 0x479 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiFriendsUI | 0x472 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiGameInviteUI | 0x473 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiGamerCardUIForXUID | 0x474 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiGamesUI | 0x47c | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiJoinSessionInProgressUI | 0x4d3 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiMarketplaceDownloadItemsUI | 0x475 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiMarketplaceUI | 0x476 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiMessagesUI | 0x4af | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiPartyUI | 0x478 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowNuiVideoRichPresenceUI | 0x4f2 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowOptionalMediaUpdateRequiredUI | 0x7d6 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowOptionalMediaUpdateRequiredUIEx | 0x7d7 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowOptionsUI | 0x4ed | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPamUI | 0x829 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPartyInviteUI | 0x306 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPartyJoinInProgressUI | 0x314 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPasscodeVerifyUI | 0x2d8 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPasscodeVerifyUIEx | 0x46d | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPaymentOptionsUI | 0x6a8 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPersonalizationUI | 0x2e1 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowPrivateChatInviteUI | 0x2db | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowQuickChatUIp | 0xb37 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowQuickLaunchUI | 0xb12 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowRecentMessageUI | 0x2dd | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowRecentMessageUIEx | 0x2de | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowReputationUI | 0x2d4 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowSignupCreditCardUI | 0x2da | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowSocialPostUI | 0xb38 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowStorePickerUI | 0x3bd | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowTFAUI | 0x59c | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowTermsOfUseUI | 0x3be | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowUpdaterUI | 0x2c9 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowVideoChatInviteUI | 0x2e4 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowVideoRichPresenceUI | 0x3c8 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowVoiceSettingsUI | 0x2e3 | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |
| XamShowWhatsOnUI | 0x3bb | DWORD (DWORD user_index, ..., XOVERLAPPED* ov) | opens a Guide dialog; async through the overlapped | no dialog exists on Mac: with ov -> xeXamDispatchHeadless (xam_ui.cpp ~520) completing with 0x4C7 ERROR_CANCELLED and return 0x3E5 ERROR_IO_PENDING; without ov return 0x4C7. Never 0 (caller would read outputs never written) | M | clean-room |

#### XUI object model (144)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XuiAnimRun | 0x320 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiBroadcastMessage | 0x377 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiBubbleMessage | 0x322 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiClassDerivesFrom | 0x807 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlAttachVisual | 0x38a | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlGetItemAssociation | 0x391 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlGetNavigation | 0x396 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlGetVisual | 0x395 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlIsBackButton | 0x323 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlIsNavButton | 0x324 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlPlayOptionalVisual | 0x370 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlSetItemAssociation | 0x204 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiControlWantsUnfocusedInput | 0x81b | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiCreateObject | 0x325 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiDestroyObject | 0x326 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiDynamicCast | 0x327 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiEditGetTextLimit | 0x380 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiEditSetTextFormatInfo | 0x39c | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiEditSetTextLimit | 0x37f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementAddChild | 0x328 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementDisallowRecursiveTimelineControl | 0x378 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementDiscardResources | 0x3b8 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementEnableInput | 0x372 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementFindNamedFrame | 0x329 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetChildById | 0x32a | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetDescendantById | 0x83f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetFirstChild | 0x32b | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetFocus | 0x32c | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetFocusUser | 0x32d | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetFullXForm | 0x831 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetId | 0x32e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetLastChild | 0x32f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetNext | 0x330 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetOpacity | 0x37d | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetParent | 0x331 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetPivot | 0x815 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetPosition | 0x3df | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetPrev | 0x816 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetScale | 0x817 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetScreenPositionCenter | 0x88b | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetTimeline | 0x3a3 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetUserData | 0x80d | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetUserFocus | 0x332 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementGetXForm | 0x3b0 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementHasFocus | 0x399 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementInitFocus | 0x333 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementInitUserFocus | 0x334 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementInputEnabled | 0x373 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementInsertChild | 0x385 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementIsDescendant | 0x3a5 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementLayoutTree | 0x82a | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementPlayNamedFrames | 0x814 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementPlayTimeline | 0x335 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetBounds | 0x336 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetFocus | 0x337 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetHittable | 0x813 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetOpacity | 0x37e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetPivot | 0x818 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetPosition | 0x3b1 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetRotation | 0x819 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetScale | 0x81a | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetUserData | 0x80e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementSetUserFocus | 0x338 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementTreeGetFocus | 0x339 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementTreeHasFocus | 0x3e2 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiElementUnlink | 0x384 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiFigureClose | 0x3e3 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiFigureGetShape | 0x3ac | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiFigureSetFill | 0x38e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiFigureSetShape | 0x3f9 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiFigureSetTexture | 0x390 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiFindClass | 0x33a | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiGetBaseClass | 0x809 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiGetBaseObject | 0x33c | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiGetClass | 0x33d | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiGetObjectClass | 0x33e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiGetOuter | 0x33f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiImageElementGetImagePath | 0x394 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiImageElementSetImagePath | 0x393 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiIsInstanceOf | 0x374 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiKillTimer | 0x371 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiListEnableItemOverride | 0x3b5 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiListGetDefaultItemSize | 0x3b6 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiLoadFromBinary | 0x341 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiLoadVisualFromBinary | 0x80a | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiMatrixMultiply | 0x3af | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiNavButtonGetPressPath | 0x345 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiObjectFromHandle | 0x346 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiObjectGetProperty | 0x347 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiObjectGetPropertyDef | 0x82e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiObjectGetPropertyId | 0x348 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiObjectSetProperty | 0x37c | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiProcessInput | 0x349 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiProgressBarGetRange | 0x812 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiProgressBarGetValue | 0x389 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiProgressBarSetRange | 0x387 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiProgressBarSetValue | 0x388 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceClose | 0x3a1 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceComposeLocator | 0x375 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceGetBuffer | 0x80b | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceGetPackageEntryCount | 0x81f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceGetPackageEntryInfo | 0x81e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceGetTotalSize | 0x80c | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceLoadAll | 0x392 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceLocatorIsAbsolute | 0x376 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceOpen | 0x39f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceOpenAndVerifyNoLoc | 0xa66 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceOpenNoLoc | 0x81c | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceOpenPackage | 0x820 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceRead | 0x3a0 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceReleasePackage | 0x81d | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiResourceSeek | 0x3b7 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneCreate | 0x357 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneEnableTransitionDependency | 0x48f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneInterruptTransitions | 0x39e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneIsInTransition | 0x527 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneNavigateBack | 0x358 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneNavigateBackToFirst | 0x386 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneNavigateFirst | 0x359 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSceneNavigateForward | 0x35a | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiScenePlayBackFromTransition | 0x35b | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiScenePlayBackToTransition | 0x35c | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiScenePlayFromTransition | 0x35d | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiScenePlayToTransition | 0x35e | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSendMessage | 0x35f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSetMessageFilter | 0x3a6 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSetTimer | 0x364 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSliderGetRange | 0x38f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSliderGetStep | 0x810 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSliderGetValue | 0x382 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSliderSetRange | 0x383 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSliderSetStep | 0x811 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiSliderSetValue | 0x381 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiTabSceneGetCount | 0x80f | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiTabSceneGetCurrentTab | 0x3ba | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiTabSceneGoto | 0x3b9 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiTextElementGetText | 0x366 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiTextElementMeasureText | 0x837 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiTextElementSetText | 0x363 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiTimersRun | 0x365 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiVec2TransformCoord | 0x3ae | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiVisualCreateInstance | 0x3a2 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiVisualGetBasePath | 0x343 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |
| XuiVisualSetBasePath | 0x367 | HRESULT / handle (...) | XUI scene, element, control, resource API | left: no XUI runtime. HRESULT -> 0x80004005 (E_FAIL) with zero outs; handle-returning -> NULL; BOOL -> 0; void -> no-op | M | left |

#### XUI runtime lifecycle (6)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XuiApplyLocale | 0x321 | HRESULT (...) | XUI runtime setup | XuiInit/RegisterClass: 0x80004005 (E_FAIL) so a title that hosts XUI knows XUI is absent; Uninit/Unregister 0 | M | left |
| XuiInit | 0x340 | HRESULT (...) | XUI runtime setup | XuiInit/RegisterClass: 0x80004005 (E_FAIL) so a title that hosts XUI knows XUI is absent; Uninit/Unregister 0 | M | left |
| XuiRegisterClass | 0x34a | HRESULT (...) | XUI runtime setup | XuiInit/RegisterClass: 0x80004005 (E_FAIL) so a title that hosts XUI knows XUI is absent; Uninit/Unregister 0 | M | left |
| XuiSetLocale | 0x360 | HRESULT (...) | XUI runtime setup | XuiInit/RegisterClass: 0x80004005 (E_FAIL) so a title that hosts XUI knows XUI is absent; Uninit/Unregister 0 | M | left |
| XuiUninit | 0x361 | HRESULT (...) | XUI runtime setup | XuiInit/RegisterClass: 0x80004005 (E_FAIL) so a title that hosts XUI knows XUI is absent; Uninit/Unregister 0 | M | left |
| XuiUnregisterClass | 0x362 | HRESULT (...) | XUI runtime setup | XuiInit/RegisterClass: 0x80004005 (E_FAIL) so a title that hosts XUI knows XUI is absent; Uninit/Unregister 0 | M | left |

#### XUI render (31)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XuiAttachTextureBrush | 0x3a7 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiBrushGetTexture | 0x83d | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiCreateSolidBrush | 0x39d | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiCreateTextureBrush | 0x38b | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiDestroyBrush | 0x38c | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiDrawShape | 0x3aa | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiElementBeginRender | 0x3a8 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiElementEndRender | 0x3a9 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiElementRenderChildren | 0x3b3 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiFillRect | 0x3ad | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiFreeUnusedTextures | 0x3b4 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiFreeVisuals | 0x808 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiPNGTextureLoader | 0x29a | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderBegin | 0x34b | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderCreateDC | 0x34c | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderDCDeviceChanged | 0x34d | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderDestroyDC | 0x34e | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderEnd | 0x34f | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderGetBackBufferSize | 0x350 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderGetColorSpace | 0x833 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderGetDevice | 0x82f | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderGetViewTransform | 0x832 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderGetXuiDevice | 0x29b | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderInit | 0x351 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderInitShared | 0x352 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderPresent | 0x353 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderRestoreState | 0x830 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderSetViewTransform | 0x354 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiRenderUninit | 0x355 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiSelectBrush | 0x3b2 | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |
| XuiSelectBrushEx | 0x3ab | HRESULT (...) | XUI renderer on D3D | left: no XUI runtime on Mac. Return 0x80004005 (E_FAIL); void -> no-op | M | left |


---

# Owner: stub-backfill-net
## Round 2, slice 5 (2026-11-26 22:33): net + xbdm functions no game of ours imports (89 net + 242 xbdm rows)

- xbdm: act like a retail console with no debug monitor. DmIsDebuggerPresent = 0. Every registration/marker/trace call returns 0 and does nothing; anything that would hand back a debugger object fails with 0x80004005 (E_FAIL).
- Profiler probes (__CAP_*, Irt*, PEPLE/PVPLE*) are called per function in instrumented builds: they must be empty no-ops, no logging.
- XHttp: we have no XHttp session layer, so every handle-taking call fails with ERROR_INVALID_HANDLE (6); the pure URL helpers (CrackUrl/CreateUrl) are documented WinHTTP behaviour and worth implementing.
- NetDll_XNetSetSystemLinkPort and XamPartyGetUserList are already implemented and bound in our tree (xam_net.cpp:643, xam_party.cpp:25); my list was stale for them. Skip both rows.

#### (specified) (28)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| NetDll_XHttpCrackUrlW | 0xdb | BOOL (const u16* url, DWORD len, DWORD flags, URL_COMPONENTSW*) | WinHttpCrackUrl | parse scheme/host/port/path into the component buffers per WinHTTP docs; FALSE + ERROR_WINHTTP_INVALID_URL 12005 | H | documented |
| NetDll_XHttpCreateUrl | 0xdd | BOOL (const URL_COMPONENTS*, DWORD flags, char* url, DWORD* len) | WinHttpCreateUrl (ANSI) | build "scheme://host[:port]path?extra"; too small -> FALSE + ERROR_INSUFFICIENT_BUFFER 0x7A with *len needed | H | documented |
| NetDll_XHttpCreateUrlW | 0xde | BOOL (const URL_COMPONENTSW*, DWORD, u16*, DWORD*) | WinHttpCreateUrl | same, UTF-16 | H | documented |
| NetDll_XHttpGetPerfCounters | 0xe0 | BOOL (void* counters) | perf counters | zero the struct; TRUE | M | clean-room |
| NetDll_XHttpOpenRequestUsingMemory | 0xd0 | HINTERNET (HINTERNET connect, ..., void* mem, DWORD size) | OpenRequest with caller memory | NULL + ERROR_INVALID_HANDLE 6 | M | documented |
| NetDll_XHttpQueryAuthSchemes | 0xda | BOOL (HINTERNET, DWORD* supported, DWORD* first, DWORD* target) | WinHttpQueryAuthSchemes | FALSE + ERROR_INVALID_HANDLE 6 | M | documented |
| NetDll_XHttpQueryOption | 0xd6 | BOOL (HINTERNET, DWORD option, void* buf, DWORD* len) | WinHttpQueryOption | no XHttp sessions exist: FALSE + ERROR_INVALID_HANDLE 6 for every handle | M | documented |
| NetDll_XHttpResetPerfCounters | 0xdf | BOOL () | reset | TRUE | M | clean-room |
| NetDll_XHttpSetCredentials | 0xd9 | BOOL (HINTERNET, DWORD targets, DWORD scheme, const char* user, const char* pass, void*) | WinHttpSetCredentials | FALSE + ERROR_INVALID_HANDLE 6 | M | documented |
| NetDll_XNetDnsReverseLookup | 0x55 | INT (XNCALLER, IN_ADDR, WSAEVENT, XNDNS**) | reverse DNS | return WSAHOST_NOT_FOUND 11001, *out=NULL | M | documented |
| NetDll_XNetDnsReverseRelease | 0x56 | INT (XNCALLER, XNDNS*) | free | 0 | M | documented |
| NetDll_XNetGetSystemLinkPort | 0x53 | INT (XNCALLER, WORD* port) | reads it | *port = value stored by Set (default 3074 BE 0x0C02); return 0 | H | clean-room |
| NetDll_XNetGetXnAddrPlatform | 0x52 | DWORD (XNADDR*, DWORD* platform) | platform of a peer | *platform = 0 (Xbox 360); return 0 | M | clean-room |
| NetDll_XNetReplaceKey | 0x51 | INT (XNCALLER, const XNKID* old, const XNKID* new) | swap a registered key | if old is registered (NetDll_XNetRegisterKey_entry table) replace id and return 0, else WSAEINVAL 10022 | M | clean-room |
| NetDll_XNetSetSystemLinkPort | 0x54 | INT (XNCALLER caller, WORD port_be) | sets the system-link UDP port | NetDll_XNetSetSystemLinkPort_entry already exists in xam_net.cpp: check the export table binds it and drop the duplicate stub | H | upstream |
| XamMuteSound | 0x1ca | void (BOOL) | mute system sounds | no-op | H | clean-room |
| XamPartyGetAccessLevel | 0xb18 | DWORD (DWORD*) | access level | *out=0; return 0 | M | clean-room |
| XamPartyGetFormation | 0xb14 | DWORD (DWORD*) | party formation | *out=0; return 0 | M | clean-room |
| XamPartyGetInfo | 0xb0a | DWORD (void* info) | party info | zero; return 0x807D0003-style "not in party" -> use 0x80004005 E_FAIL | L | clean-room |
| XamPartyGetInfoEx | 0xb1c | DWORD (...) | same | 0x80004005 | L | clean-room |
| XamPartyGetJoinable | 0xb09 | DWORD (BOOL*) | joinable flag | *out=0; return 0 | M | clean-room |
| XamPartyGetState | 0xb0f | DWORD (DWORD* state) | party state | *state = 0 (not in party); return 0 | M | clean-room |
| XamPartyGetUserList | 0xaff | DWORD (DWORD user_index? , XPARTY_USER_LIST*) | party members | XamPartyGetUserList_entry already exists in xam_party.cpp: check the export table binds it (canary kStub returns X_ERROR_FUNCTION_FAILED-style no party) | H | upstream |
| XamPartyGetUserListInternal | 0xb07 | DWORD (...) | same, internal | forward to XamPartyGetUserList_entry | M | clean-room |
| XamPartyIsCoordinator | 0xb13 | BOOL () | host of party | 0 | H | clean-room |
| XamVoiceGetBatteryStatus | 0x310 | DWORD (DWORD user_index, DWORD* status) | headset battery | *status=0; 0x48F ERROR_DEVICE_NOT_CONNECTED (keep in step with XamVoiceHeadsetPresent_entry) | M | clean-room |
| XamVoiceRecordUserPrivileges | 0x486 | DWORD (...) | voice privileges | 0 | M | clean-room |
| XamVoiceSetAudioCaptureRoutine | 0x319 | DWORD (void* cb) | capture hook | 0, never call back | M | clean-room |

#### NetDll UPnP (14)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| NetDll_UpnpActionCalculateWorkBufferSize | 0x101 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpActionCreate | 0x102 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpActionGetResults | 0x103 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpCleanup | 0xfc | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpCloseHandle | 0x108 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpDescribeCreate | 0xff | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpDescribeGetResults | 0x100 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpDoWork | 0x107 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpEventCreate | 0x104 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpEventGetCurrentState | 0x105 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpEventUnsubscribe | 0x106 | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpSearchCreate | 0xfd | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpSearchGetDevices | 0xfe | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |
| NetDll_UpnpStartup | 0xfb | INT/HRESULT (...) | UPnP device discovery and actions | WSA-style INT ones: SOCKET_ERROR(-1) + WSASetLastError(WSAENETDOWN 10050); Startup 0; Cleanup/CloseHandle 0 | M | clean-room |

#### NetDll XmlDownload (5)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| NetDll_XmlDownloadContinue | 0x98 | HRESULT (...) | LIVE XML download helper | 0x80004005 (E_FAIL); GetParseTime/GetReceivedDataSize 0 | M | clean-room |
| NetDll_XmlDownloadGetParseTime | 0x9a | HRESULT (...) | LIVE XML download helper | 0x80004005 (E_FAIL); GetParseTime/GetReceivedDataSize 0 | M | clean-room |
| NetDll_XmlDownloadGetReceivedDataSize | 0x9b | HRESULT (...) | LIVE XML download helper | 0x80004005 (E_FAIL); GetParseTime/GetReceivedDataSize 0 | M | clean-room |
| NetDll_XmlDownloadStart | 0x97 | HRESULT (...) | LIVE XML download helper | 0x80004005 (E_FAIL); GetParseTime/GetReceivedDataSize 0 | M | clean-room |
| NetDll_XmlDownloadStop | 0x99 | HRESULT (...) | LIVE XML download helper | 0x80004005 (E_FAIL); GetParseTime/GetReceivedDataSize 0 | M | clean-room |

#### Xnp internals (QoS history, tools, ethernet) (10)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| NetDll_XnpConfigUPnPPortAndExternalAddr | 0x8f | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpEthernetInterceptSetExtendedReceiveCallback | 0x86 | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpEthernetInterceptXmitAsIp | 0x8e | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpQosHistoryGetAggregateMeasurement | 0x8a | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpQosHistoryGetEntries | 0x89 | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpQosHistoryLoad | 0x87 | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpQosHistorySaveMeasurements | 0x88 | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpToolIpProxyInject | 0x8c | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpToolSetCallbacks | 0x8b | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |
| NetDll_XnpUpdateConfigParams | 0x8d | INT (...) | XNet internals | 0, no effect; Get* zero outs | M | clean-room |

#### Xnp internals (keys, logon) (8)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| NetDll_XnpGetKeyList | 0x82 | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |
| NetDll_XnpGetQosLookupList | 0x83 | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |
| NetDll_XnpGetSecAssocList | 0x81 | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |
| NetDll_XnpLogonClearChallenge | 0x7f | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |
| NetDll_XnpLogonGetChallenge | 0x7e | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |
| NetDll_XnpLogonSetChallengeResponse | 0x80 | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |
| NetDll_XnpPersistTitleState | 0x84 | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |
| NetDll_XnpReplaceKeyForCallerType | 0x85 | INT (...) | XNet internals | 0 with zero outs (empty lists) | M | clean-room |

#### Party (other) (17)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamPartyAddLocalUsers | 0xb03 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyAutomationInprocCall | 0xb0e | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyCreate | 0xafc | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyGetNetworkCounters | 0xb11 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyGetRoutingTable | 0xb0d | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyJoin | 0xb01 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyJoinEx | 0xb1b | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyKickUser | 0xb02 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyLeave | 0xafd | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyOverrideNatType | 0xb17 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartyRemoveLocalUsers | 0xb06 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartySendInvite | 0xb15 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartySendInviteDeprecated | 0xafe | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartySetConnectivityGraph | 0xb0c | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartySetJoinable | 0xb08 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartySetTestDelay | 0xb16 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |
| XamPartySetTestFlags | 0xb19 | DWORD (...) | party create/join/invite | 0x80004005 E_FAIL (no LIVE party); Set*/Test* 0 | M | clean-room |

#### Voice mic array (Kinect) (7)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XamVoiceDisableMicArray | 0x491 | DWORD (...) | Kinect mic array | 0x48F ERROR_DEVICE_NOT_CONNECTED; zero outs | H | clean-room |
| XamVoiceGetDirectionalData | 0x31a | DWORD (...) | Kinect mic array | 0x48F ERROR_DEVICE_NOT_CONNECTED; zero outs | H | clean-room |
| XamVoiceGetMicArrayAudio | 0x3dc | DWORD (...) | Kinect mic array | 0x48F ERROR_DEVICE_NOT_CONNECTED; zero outs | H | clean-room |
| XamVoiceGetMicArrayFilenameDesc | 0x4a6 | DWORD (...) | Kinect mic array | 0x48F ERROR_DEVICE_NOT_CONNECTED; zero outs | H | clean-room |
| XamVoiceMuteMicArray | 0x48d | DWORD (...) | Kinect mic array | 0x48F ERROR_DEVICE_NOT_CONNECTED; zero outs | H | clean-room |
| XamVoiceSetMicArrayBeamAngle | 0x4a3 | DWORD (...) | Kinect mic array | 0x48F ERROR_DEVICE_NOT_CONNECTED; zero outs | H | clean-room |
| XamVoiceSetMicArrayIdleUsers | 0x48c | DWORD (...) | Kinect mic array | 0x48F ERROR_DEVICE_NOT_CONNECTED; zero outs | H | clean-room |

#### xbdm actions (109)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| DmAbortProfiling | 0xa2 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmAddUser | 0x3d | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmAllocatePoolWithTag | 0x2 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCloseCounters | 0x3 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCloseCounters_0 | 0x37 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCloseCounters_1 | 0x39 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCloseCounters_2 | 0x7c | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCloseLoadedModules | 0x4 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCloseModuleSections_ | 0x5 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCloseNotificationSession | 0x6 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmClosePerformanceCounter | 0x7 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmContinueThread | 0x8 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCrashDump | 0x53 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmCreateSystemThread | 0xb4 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmEnableSecurity | 0x3e | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmEnableStackTrace | 0x4c | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmExecuteThreadRPC | 0x174 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmGo | 0x13 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmHaltThread | 0x14 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmInsertAllocationEntry | 0x4f | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmLoadDebuggerExtension | 0xb2 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmLoadExtension | 0x17 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmMarkFileEventWorkerThreadBegin | 0x9f | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmMarkFileEventWorkerThreadEnd | 0xa0 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmMarkPseudoCreateBegin | 0x9b | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmMarkPseudoCreateEnd | 0x9c | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmMarkPseudoEventBegin | 0x9d | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmMarkPseudoEventEnd | 0x9e | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmMountFdfxVolume | 0x82 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetCaptureStart | 0xa3 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetCaptureStop | 0xa4 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimGetNumIpv4Redirects | 0xe2 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimGetNumQueues | 0xdf | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimGetQueueSettings | 0xde | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimGetQueueStats | 0xdd | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimInsertIpv4Redirect | 0xe0 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimInsertQueue | 0xd8 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimModifyQueueSettings | 0xdb | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimRemoveAllQueues | 0xda | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimRemoveIpv4Redirect | 0xe1 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimRemoveQueue | 0xd9 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNetSimSetLinkStatusHidden | 0xd7 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmNotify | 0x18 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmOpenNotificationSession | 0x19 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmOpenPerformanceCounter | 0x1a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmOpticalDiscLogStart | 0x93 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmOpticalDiscLogStop | 0x94 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCComputeFrequency | 0xd3 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCDumpCounters | 0xcf | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCDumpCountersVerbose | 0xd0 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCGetCounter | 0xcc | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCGetCounterCostEstimate | 0xd1 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCGetCounterSource | 0xd2 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCGetCounters | 0xcd | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCInstallSetup | 0xc6 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCResetCounters | 0xc8 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCSetTriggerProcessor | 0xc9 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCStart | 0xca | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCStop | 0xcb | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCStopAndReport | 0xc5 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPMCUnInstallSetup | 0xc7 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPgoSaveSnapshot | 0x6e | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPgoStartDataCollection | 0x6c | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmPgoStopDataCollection | 0x6d | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmReboot | 0x1c | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRebootEx | 0x7d | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRegisterAllocationType | 0x4e | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRegisterCommandProcessor | 0x1e | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRegisterCommandProcessorEx | 0x48 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRegisterNotificationProcessor | 0x20 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRegisterPerformanceCounter | 0x21 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRemoveAllocationEntry | 0x50 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRemoveBreakpoint | 0x22 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmRemoveUser | 0x40 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSaveSystemSettings | 0x5c | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSendNotificationString | 0x24 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetBreakpoint | 0x25 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetDataBreakpoint | 0x26 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetDumpMode | 0x76 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetDumpSettings | 0x78 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetEventDeferFlags | 0x7a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetFileEventMarker | 0x9a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetInitialBreakpoint | 0x27 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetProfilingOptions | 0x5a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetThreadContext | 0x29 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetTitle | 0x2a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetTitleEx | 0x51 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetUserAccess | 0x3a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmSetXboxName | 0x2b | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStartFileEventCapture | 0x98 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStartProfiling | 0x49 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStartSamplingProfiler | 0x95 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStop | 0x2d | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStopFileEventCapture | 0x99 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStopOn | 0x2e | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStopProfiling | 0x4a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmStopSamplingProfiler | 0x96 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmTraceIsRecording | 0xb1 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmTraceSaveBuffer | 0x89 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmTraceSetBufferSize | 0x87 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmTraceSetIOThread | 0xc3 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmTraceStartRecording | 0x85 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmTraceStartRecordingFunction | 0x86 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmTraceStopRecording | 0x88 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmUnloadDebuggerExtension | 0xb3 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmUnloadExtension | 0x32 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmpGetPgoModuleHandleForBaseAddress | 0x6a | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmpOnPgoModuleLoad | 0x6b | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |
| DmpPgoCounterOverflow | 0xc0 | HRESULT (...) | devkit debug monitor | retail-like: no debug monitor. Register*/Set*/Notify/Mark*/Trace*/PMC*/Pgo*: 0 no effect; Reboot: clean exit; Create/Open/Load: 0x80004005 (E_FAIL) | H | clean-room |

#### xbdm automation (11)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| DmAutomationBindController | 0xa7 | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationClearGamepadQueue | 0xad | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationConnectController | 0xa9 | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationDisconnectController | 0xaa | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationGetInputProcess | 0xa6 | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationGetUserDefaultProfile | 0xaf | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationQueryGamepadQueue | 0xae | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationQueueGamepadState | 0xac | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationSetGamepadState | 0xab | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationSetUserDefaultProfile | 0xb0 | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |
| DmAutomationUnbindController | 0xa8 | HRESULT (...) | test-harness pad injection | return 0x80004005 (E_FAIL) (no harness pads via xbdm; our runq injects input another way) | M | clean-room |

#### xbdm queries (41)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| DmCapFreeFileHeader | 0x84 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmCapGetFileHeader | 0x83 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmCaptureStackBackTrace | 0x52 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmFindPdbSignature | 0x91 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetAdditionalTitleMemorySetting | 0xd4 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetConsoleDebugMemoryStatus | 0xd6 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetConsoleFeatures | 0xdc | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetDebugMemorySize | 0xd5 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetDebuggerConnection | 0x175 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetDumpMode | 0x75 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetDumpSettings | 0x77 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetEventDeferFlags | 0x79 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetFileAccessCount | 0x55 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetHttpRegistration | 0xc2 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetModuleLongName | 0xb | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetMouseChanges | 0x90 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetProcAddress | 0xc | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetProfilingStatus | 0x92 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetSamplingProfilerInfo | 0x97 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetSystemInfo | 0xa1 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetThreadContext | 0xd | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetUserAccess | 0x3b | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetUtilityDriveInfo | 0x58 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetXbeInfo | 0x10 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmGetXexHeaderField | 0x8f | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmIsBreakpoint | 0x38 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmIsFastCAPEnabled | 0x54 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmIsSecurityEnabled | 0x3f | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmIsThreadStopped | 0x16 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmQueryAllocationTypeName | 0x4d | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmQueryMemoryStatistics | 0x4b | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmQueryPerformanceCounterHandle | 0x1b | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmQuerySystemSettings | 0x5b | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmQueryTitleMemoryStatistics | 0xa5 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmThreadUserData | 0x31 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmWalkCommittedMemory | 0x7b | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmWalkLoadedModules | 0x33 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmWalkLoadedModulesEx | 0x8e | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmWalkModuleSections | 0x34 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmWalkPerformanceCounters | 0x35 | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |
| DmWalkUserList | 0x3c | HRESULT (...) | devkit debug monitor queries | no debugger: zero outs, return 0x80004005 (E_FAIL); Is* 0 | H | clean-room |

#### xbdm (1)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| DmIsDebuggerPresent | 0x15 | BOOL () | debugger attached | 0 | H | documented |

#### Profiler / PGO probes (21)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| IrtAutoSweepA | 0x73 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| IrtAutoSweepW | 0x72 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| IrtClientAbort | 0x6f | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| IrtPogoInit | 0x70 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| IrtSetStaticInfo | 0x71 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PEPLELookup | 0xb5 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PEPLELookupCompact | 0xb6 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLEFilteredLookup | 0xba | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLEFilteredLookupCompact | 0xbb | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLEFilteredLookupCompactMDS | 0xbc | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLELookup | 0xb7 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLELookupCompact | 0xb8 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLELookupCompactMDS | 0xb9 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLETemplatedLookup | 0xbd | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLETemplatedLookupCompact | 0xbe | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| PVPLETemplatedLookupCompactMDS | 0xbf | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| UpdateMDSProbeState | 0xc1 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| __CAP_End_Profiling | 0x42 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| __CAP_Enter_Function | 0x46 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| __CAP_Exit_Function | 0x47 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |
| __CAP_Start_Profiling | 0x41 | void (...) | CAP profiler, PGO and instrumentation probes | no-op (must stay cheap: probes run per call) | H | clean-room |

#### XLF lock-free containers (xbdm) (59)

| Function | Ord | Signature | Behaviour | Mac result | Conf | Origin |
|---|---|---|---|---|---|---|
| XLFAllocate | 0x12c | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFEndLog | 0x168 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFFree | 0x12d | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableAdd | 0x14a | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableAllocated | 0x14b | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableCreate | 0x14c | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableDestroy | 0x14d | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableGetEntryCount | 0x14e | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableIsEmpty | 0x14f | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableRemove | 0x151 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableRemoveFirst | 0x150 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFHashTableUnsafeDump | 0x152 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFInitializeLog | 0x165 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFInitializeUserLog | 0x166 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFLogBuffer | 0x16b | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFLogMessageStats | 0x16c | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFLogPrint | 0x169 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFLogPrintV | 0x16a | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolAcquireLock | 0x154 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolAllocated | 0x155 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolCreate | 0x156 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolCreateLock | 0x157 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolDestroy | 0x158 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolDestroyLock | 0x159 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolIncreaseEvents | 0x15a | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolIncreaseLocks | 0x15b | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolInitializeLock | 0x15c | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolNumberOfEvents | 0x15d | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolNumberOfLocks | 0x15e | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPoolReleaseLock | 0x15f | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueAdd | 0x140 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueAllocated | 0x141 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueCreate | 0x142 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueDestroy | 0x143 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueGetEntryCount | 0x144 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueIsEmpty | 0x145 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueRemove | 0x147 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueRemoveFirst | 0x146 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFPriorityQueueUnsafeDump | 0x148 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueAdd | 0x12e | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueAllocated | 0x12f | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueCreate | 0x130 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueDestroy | 0x131 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueGetEntryCount | 0x132 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueIsEmpty | 0x133 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueRemove | 0x134 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFQueueUnsafeDump | 0x135 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackAllocated | 0x136 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackCreate | 0x137 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackDestroy | 0x138 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackGetEntryCount | 0x139 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackIsEmpty | 0x13a | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackPop | 0x13b | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackPush | 0x13c | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStackUnsafeDump | 0x13d | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStartLog | 0x163 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLFStartUserLog | 0x164 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLockFreeGetErrorHandler | 0x172 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
| XLockFreeSetErrorHandler | 0x173 | varies | lock-free queue/stack/hash/pool/log used by devkit tools | left: no title of ours links them via xbdm; Create -> NULL/0x80004005 (E_FAIL), Is* 1(empty), counts 0, logs no-op | M | left |
