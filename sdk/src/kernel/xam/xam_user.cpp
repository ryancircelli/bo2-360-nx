/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

// Disable warnings about unused parameters for kernel functions
#pragma GCC diagnostic ignored "-Wunused-parameter"

#include <cstring>
#include <mutex>
#include <set>

#include <rex/cvar.h>
#include <rex/kernel/xam/private.h>
#include <rex/logging.h>
#include <rex/math.h>
#include <rex/hook.h>
#include "../quiet_return.h"
#include <rex/types.h>
#include <rex/string.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/user_profile.h>
#include <rex/system/xenumerator.h>
#include <rex/system/xio.h>
#include <rex/system/xthread.h>
#include <rex/system/xtypes.h>

REXCVAR_DEFINE_UINT32(user_language, 1, "Kernel", "User's language ID");
REXCVAR_DEFINE_BOOL(xam_grant_local_privileges, true, "Kernel",
                    "Grant local profiles the multiplayer and communications privileges (false denies all)");

namespace rex {
namespace kernel {
namespace xam {
using namespace rex::system;
using namespace rex::system::xam;

i32 XamUserGetXUID_entry(u32 user_index, u32 type_mask, mapped_u64 xuid_ptr) {
  assert_true(type_mask == 1 || type_mask == 2 || type_mask == 3 || type_mask == 4 ||
              type_mask == 7);
  if (!xuid_ptr) {
    return X_E_INVALIDARG;
  }
  uint32_t result = X_E_NO_SUCH_USER;
  uint64_t xuid = 0;
  if (user_index < 4) {
    if (const auto* user_profile = REX_KERNEL_STATE()->user_profile(user_index)) {
      auto type = user_profile->type() & type_mask;
      if (type & (2 | 4)) {
        // maybe online profile?
        xuid = user_profile->xuid();
        result = X_E_SUCCESS;
      } else if (type & 1) {
        // maybe offline profile?
        xuid = user_profile->xuid();
        result = X_E_SUCCESS;
      }
    }
  } else {
    result = X_E_INVALIDARG;
  }
  *xuid_ptr = xuid;
  return result;
}

u32 XamUserGetSigninState_entry(u32 user_index) {
  uint32_t signin_state = 0;
  if (user_index < 4) {
    if (const auto* user_profile = REX_KERNEL_STATE()->user_profile(user_index)) {
      signin_state = user_profile->signin_state();
    }
  }
  return signin_state;
}

typedef struct {
  rex::be<uint64_t> xuid;
  rex::be<uint32_t> unk08;  // maybe zero?
  rex::be<uint32_t> signin_state;
  rex::be<uint32_t> unk10;  // ?
  rex::be<uint32_t> unk14;  // ?
  char name[16];
} X_USER_SIGNIN_INFO;
static_assert_size(X_USER_SIGNIN_INFO, 40);

i32 XamUserGetSigninInfo_entry(u32 user_index, u32 flags, ppc_ptr_t<X_USER_SIGNIN_INFO> info) {
  if (!info) {
    return X_E_INVALIDARG;
  }

  std::memset(info, 0, sizeof(X_USER_SIGNIN_INFO));
  const auto* user_profile = REX_KERNEL_STATE()->user_profile(user_index);
  if (!user_profile) {
    return X_E_NO_SUCH_USER;
  }

  info->xuid = user_profile->xuid();
  info->signin_state = user_profile->signin_state();
  rex::string::copy_truncating(info->name, user_profile->name(), rex::countof(info->name));
  return X_E_SUCCESS;
}

u32 XamUserGetName_entry(u32 user_index, mapped_string buffer, u32 buffer_len) {
  if (user_index >= 4) {
    return X_E_INVALIDARG;
  }

  const auto* user_profile = REX_KERNEL_STATE()->user_profile(user_index);
  if (!user_profile) {
    return X_E_NO_SUCH_USER;
  }

  const auto& user_name = user_profile->name();
  rex::string::copy_truncating(buffer, user_name, std::min(buffer_len, uint32_t(16)));
  return X_E_SUCCESS;
}

u32 XamUserGetGamerTag_entry(u32 user_index, mapped_wstring buffer, u32 buffer_len) {
  if (user_index >= 4) {
    return X_E_INVALIDARG;
  }

  const auto* user_profile = REX_KERNEL_STATE()->user_profile(user_index);
  if (!user_profile) {
    return X_E_NO_SUCH_USER;
  }

  if (!buffer || buffer_len < 16) {
    return X_E_INVALIDARG;
  }

  auto user_name = rex::string::to_utf16(user_profile->name());
  rex::string::copy_and_swap_truncating(buffer, user_name, std::min(buffer_len, uint32_t(16)));
  return X_E_SUCCESS;
}

typedef struct {
  rex::be<uint32_t> setting_count;
  rex::be<uint32_t> settings_ptr;
} X_USER_READ_PROFILE_SETTINGS;
static_assert_size(X_USER_READ_PROFILE_SETTINGS, 8);

// https://github.com/oukiar/freestyledash/blob/master/Freestyle/Tools/Generic/xboxtools.cpp
uint32_t XamUserReadProfileSettingsEx(uint32_t title_id, uint32_t user_index, uint32_t xuid_count,
                                      be<uint64_t>* xuids, uint32_t setting_count,
                                      be<uint32_t>* setting_ids, uint32_t unk,
                                      be<uint32_t>* buffer_size_ptr, uint8_t* buffer,
                                      XAM_OVERLAPPED* overlapped) {
  UserProfile* user_profile = nullptr;
  if (!xuid_count) {
    assert_null(xuids);
    user_profile = REX_KERNEL_STATE()->user_profile(user_index);
  } else {
    if (xuid_count != 1 || !xuids) return X_ERROR_INVALID_PARAMETER;
    user_profile = REX_KERNEL_STATE()->user_profile_by_xuid(xuids[0]);
  }
  assert_zero(unk);  // probably flags

  // must have at least 1 to 32 settings
  if (setting_count < 1 || setting_count > 32) {
    return X_ERROR_INVALID_PARAMETER;
  }

  // buffer size pointer must be valid
  if (!buffer_size_ptr) {
    return X_ERROR_INVALID_PARAMETER;
  }

  // if buffer size is non-zero, buffer pointer must be valid
  auto buffer_size = static_cast<uint32_t>(*buffer_size_ptr);
  if (buffer_size && !buffer) {
    return X_ERROR_INVALID_PARAMETER;
  }

  uint32_t needed_header_size = 0;
  uint32_t needed_data_size = 0;
  for (uint32_t i = 0; i < setting_count; ++i) {
    needed_header_size += sizeof(X_USER_PROFILE_SETTING);
    UserProfile::Setting::Key setting_key;
    setting_key.value = static_cast<uint32_t>(setting_ids[i]);
    switch (static_cast<UserProfile::Setting::Type>(setting_key.type)) {
      case UserProfile::Setting::Type::WSTRING:
      case UserProfile::Setting::Type::BINARY:
        needed_data_size += setting_key.size;
        break;
      default:
        break;
    }
  }
  if (xuids) {
    needed_header_size *= xuid_count;
    needed_data_size *= xuid_count;
  }
  needed_header_size += sizeof(X_USER_READ_PROFILE_SETTINGS);

  uint32_t needed_size = needed_header_size + needed_data_size;
  if (!buffer || buffer_size < needed_size) {
    if (!buffer_size) {
      *buffer_size_ptr = needed_size;
    }
    return X_ERROR_INSUFFICIENT_BUFFER;
  }

  // Title ID = 0 means us.
  // 0xfffe07d1 = profile?

  if (!user_profile) {
    if (overlapped) {
      REX_KERNEL_STATE()->CompleteOverlappedImmediate(
          REX_KERNEL_MEMORY()->HostToGuestVirtual(overlapped), X_ERROR_NO_SUCH_USER);
      return X_ERROR_IO_PENDING;
    }
    return X_ERROR_NO_SUCH_USER;
  }

  // First call asks for size (fill buffer_size_ptr).
  // Second call asks for buffer contents with that size.

  // A setting this SDK does not know is not an error: like the console, answer
  // the ones it knows and report the rest as the default (XSOURCE_DEFAULT with
  // an empty value of the type the setting id names). Failing the whole call
  // used to throw away the known settings too.
  for (uint32_t i = 0; i < setting_count; ++i) {
    auto setting_id = static_cast<uint32_t>(setting_ids[i]);
    if (!user_profile->GetSetting(setting_id)) {
      REXKRNL_WARN("XamUserReadProfileSettings: setting {:08X} unknown, read as default", setting_id);
    }
  }

  auto out_header = reinterpret_cast<X_USER_READ_PROFILE_SETTINGS*>(buffer);
  auto out_setting = reinterpret_cast<X_USER_PROFILE_SETTING*>(&out_header[1]);
  out_header->setting_count = static_cast<uint32_t>(setting_count);
  out_header->settings_ptr = REX_KERNEL_MEMORY()->HostToGuestVirtual(out_setting);

  UserProfile::SettingByteStream out_stream(REX_KERNEL_MEMORY()->HostToGuestVirtual(buffer), buffer,
                                            buffer_size, needed_header_size);
  for (uint32_t n = 0; n < setting_count; ++n) {
    uint32_t setting_id = setting_ids[n];
    auto setting = user_profile->GetSetting(setting_id);

    std::memset(out_setting, 0, sizeof(X_USER_PROFILE_SETTING));
    if (!setting) {
      // XSOURCE_DEFAULT, zero value of the setting id's own type.
      UserProfile::Setting::Key setting_key;
      setting_key.value = setting_id;
      out_setting->from = 1;
      out_setting->data.type = static_cast<uint8_t>(setting_key.type);
    } else {
      out_setting->from = !setting->is_set ? 0 : setting->is_title_specific() ? 2 : 1;
    }
    if (xuids) {
      out_setting->xuid = user_profile->xuid();
    } else {
      out_setting->user_index = static_cast<uint32_t>(user_index);
    }
    out_setting->setting_id = setting_id;

    if (setting && setting->is_set) {
      setting->Append(&out_setting->data, &out_stream);
    }
    ++out_setting;
  }

  if (overlapped) {
    REX_KERNEL_STATE()->CompleteOverlappedImmediate(
        REX_KERNEL_MEMORY()->HostToGuestVirtual(overlapped), X_ERROR_SUCCESS);
    return X_ERROR_IO_PENDING;
  }
  return X_ERROR_SUCCESS;
}

u32 XamUserReadProfileSettings_entry(u32 title_id, u32 user_index, u32 xuid_count, mapped_u64 xuids,
                                     u32 setting_count, mapped_u32 setting_ids,
                                     mapped_u32 buffer_size_ptr, mapped_void buffer_ptr,
                                     ppc_ptr_t<XAM_OVERLAPPED> overlapped) {
  return XamUserReadProfileSettingsEx(title_id, user_index, xuid_count, xuids, setting_count,
                                      setting_ids, 0, buffer_size_ptr, buffer_ptr, overlapped);
}

u32 XamUserReadProfileSettingsEx_entry(u32 title_id, u32 user_index, u32 xuid_count,
                                       mapped_u64 xuids, u32 setting_count, mapped_u32 setting_ids,
                                       mapped_u32 buffer_size_ptr, u32 unk_2,
                                       mapped_void buffer_ptr,
                                       ppc_ptr_t<XAM_OVERLAPPED> overlapped) {
  return XamUserReadProfileSettingsEx(title_id, user_index, xuid_count, xuids, setting_count,
                                      setting_ids, unk_2, buffer_size_ptr, buffer_ptr, overlapped);
}

u32 XamUserWriteProfileSettings_entry(u32 title_id, u32 user_index, u32 setting_count,
                                      ppc_ptr_t<X_USER_PROFILE_SETTING> settings,
                                      ppc_ptr_t<XAM_OVERLAPPED> overlapped) {
  if (!setting_count || !settings) {
    return X_ERROR_INVALID_PARAMETER;
  }

  auto* user_profile = REX_KERNEL_STATE()->user_profile(user_index);
  if (!user_profile) {
    if (overlapped) {
      REX_KERNEL_STATE()->CompleteOverlappedImmediate(overlapped.guest_address(),
                                                      X_ERROR_NO_SUCH_USER);
      return X_ERROR_IO_PENDING;
    }
    return X_ERROR_NO_SUCH_USER;
  }

  REXKRNL_INFO("XamUserWriteProfileSettings: user {} ({}), {} setting(s), first {:08X}", user_index,
               user_profile->name(), setting_count, (uint32_t)settings[0].setting_id);

  // Update and save settings.
  for (uint32_t n = 0; n < setting_count; ++n) {
    const X_USER_PROFILE_SETTING& setting = settings[n];

    auto setting_type = static_cast<UserProfile::Setting::Type>(setting.data.type);
    if (setting_type == UserProfile::Setting::Type::UNSET) {
      continue;
    }

    REXKRNL_DEBUG(
        "XamUserWriteProfileSettings: setting index [{}]:"
        " from={} setting_id={:08X} data.type={}",
        n, (uint32_t)setting.from, (uint32_t)setting.setting_id, setting.data.type);

    switch (setting_type) {
      case UserProfile::Setting::Type::CONTENT:
      case UserProfile::Setting::Type::BINARY: {
        uint8_t* binary_ptr = REX_KERNEL_MEMORY()->TranslateVirtual(setting.data.binary.ptr);
        size_t binary_size = setting.data.binary.size;
        std::vector<uint8_t> bytes;
        if (setting.data.binary.ptr) {
          // Copy provided data
          bytes.resize(binary_size);
          std::memcpy(bytes.data(), binary_ptr, binary_size);
        } else {
          // Data pointer was NULL, so just fill with zeroes
          bytes.resize(binary_size, 0);
        }
        user_profile->AddSetting(
            std::make_unique<xam::UserProfile::BinarySetting>(setting.setting_id, bytes));
      } break;
      case UserProfile::Setting::Type::WSTRING:
      case UserProfile::Setting::Type::DOUBLE:
      case UserProfile::Setting::Type::FLOAT:
      case UserProfile::Setting::Type::INT32:
      case UserProfile::Setting::Type::INT64:
      case UserProfile::Setting::Type::DATETIME:
      default: {
        REXKRNL_ERROR("XamUserWriteProfileSettings: Unimplemented data type {}", setting_type);
      } break;
    };
  }

  if (overlapped) {
    REX_KERNEL_STATE()->CompleteOverlappedImmediate(overlapped.guest_address(), X_ERROR_SUCCESS);
    return X_ERROR_IO_PENDING;
  }
  return X_ERROR_SUCCESS;
}

u32 XamUserCheckPrivilege_entry(u32 user_index, u32 mask, mapped_u32 out_value) {
  // checking all users?
  if (user_index != 0xFF) {
    if (user_index >= 4) {
      return X_ERROR_INVALID_PARAMETER;
    }

    if (!REX_KERNEL_STATE()->user_profile(user_index)) {
      return X_ERROR_NO_SUCH_USER;
    }
  }

  // Offline profiles have no Live account, so Live-only privileges stay denied.
  // The ones local and split screen play need are granted to every local
  // profile (Black Ops II asks for 254 when a controller joins the lobby).
  const bool granted = REXCVAR_GET(xam_grant_local_privileges) &&
                       (mask == 254 /* XPRIVILEGE_MULTIPLAYER_SESSIONS */ ||
                        mask == 252 /* XPRIVILEGE_COMMUNICATIONS */ ||
                        mask == 251 /* XPRIVILEGE_COMMUNICATIONS_FRIENDS_ONLY */);
  {
    static std::mutex logged_mutex;
    static std::set<uint32_t> logged;
    std::lock_guard lock(logged_mutex);
    if (logged.insert((user_index << 8) | (mask & 0xFF)).second) {
      REXKRNL_INFO("XamUserCheckPrivilege: user {} privilege {} -> {}", user_index, mask,
                   granted ? "granted" : "denied");
    }
  }
  *out_value = granted ? 1 : 0;
  return X_ERROR_SUCCESS;
}

u32 XamUserContentRestrictionGetFlags_entry(u32 user_index, mapped_u32 out_flags) {
  if (!REX_KERNEL_STATE()->user_profile(user_index)) {
    return X_ERROR_NO_SUCH_USER;
  }

  // No restrictions?
  *out_flags = 0;
  return X_ERROR_SUCCESS;
}

u32 XamUserContentRestrictionGetRating_entry(u32 user_index, u32 unk1, mapped_u32 out_unk2,
                                             mapped_u32 out_unk3) {
  if (!REX_KERNEL_STATE()->user_profile(user_index)) {
    return X_ERROR_NO_SUCH_USER;
  }

  // Some games have special case paths for 3F that differ from the failure
  // path, so my guess is that's 'don't care'.
  *out_unk2 = 0x3F;
  *out_unk3 = 0;
  return X_ERROR_SUCCESS;
}

u32 XamUserContentRestrictionCheckAccess_entry(u32 user_index, u32 unk1, u32 unk2, u32 unk3,
                                               u32 unk4, mapped_u32 out_unk5, u32 overlapped_ptr) {
  *out_unk5 = 1;

  if (overlapped_ptr) {
    // TODO(benvanik): does this need the access arg on it?
    REX_KERNEL_STATE()->CompleteOverlappedImmediate(overlapped_ptr, X_ERROR_SUCCESS);
  }

  return X_ERROR_SUCCESS;
}

u32 XamUserIsOnlineEnabled_entry(u32 user_index) {
  if (user_index != 0 && REX_KERNEL_STATE()->user_profile(user_index)) return 0;
  return 1;
}

u32 XamUserGetMembershipTier_entry(u32 user_index) {
  if (user_index >= 4) {
    return X_ERROR_INVALID_PARAMETER;
  }
  // The return value is the tier itself, never an error code: an error here
  // reads as a tier of 0x525 to the game. Profiles 2 to 4 are offline-only
  // (XamUserIsOnlineEnabled returns 0 for them), so they report no tier.
  const auto profile = REX_KERNEL_STATE()->user_profile(user_index);
  if (!profile || user_index != 0) {
    return 0 /* none */;
  }
  return 6 /* 6 appears to be Gold */;
}

// Local profile index for an offline XUID (the only kind this SDK hands out).
static bool FindUserIndexForXuid(uint64_t xuid, uint32_t* index_out) {
  if (!xuid) return false;
  for (uint32_t i = 0; i < 4; ++i) {
    const auto profile = REX_KERNEL_STATE()->user_profile(i);
    if (profile && profile->xuid() == xuid) {
      *index_out = i;
      return true;
    }
  }
  return false;
}

u32 XamUserGetIndexFromXUID_entry(u64 xuid, u32 flags, mapped_u32 index_ptr) {
  if (!index_ptr) return X_E_INVALIDARG;
  uint32_t index = 0;
  if (!FindUserIndexForXuid(xuid, &index)) return X_E_NO_SUCH_USER;
  *index_ptr = index;
  return X_E_SUCCESS;
}

u32 XamUserGetMembershipTierFromXUID_entry(u64 xuid) {
  uint32_t index = 0;
  if (!FindUserIndexForXuid(xuid, &index)) return 0;
  return XamUserGetMembershipTier_entry(index);
}

u32 XamUserGetOnlineCountryFromXUID_entry(u64 xuid) {
  // 103 = United States (XONLINE_COUNTRY_UNITED_STATES), the console default.
  return 103;
}

u32 XamUserIsGuest_entry(u32 user_index) {
  // Every local profile here is a full offline profile, never a guest.
  return 0;
}

// Black Ops II (sub_825DB540) treats any result other than 0 or ERROR_IO_PENDING
// as failure. The old stub left r3 untouched, so it "returned" the user index:
// success for player 1 by accident, failure for players 2 to 4.
u32 XamUserGetAgeGroup_entry(u32 user_index, mapped_u32 age_group_ptr, u32 overlapped_ptr) {
  X_RESULT result = X_ERROR_SUCCESS;
  if (user_index >= 4) {
    result = X_ERROR_INVALID_PARAMETER;
  } else if (!REX_KERNEL_STATE()->user_profile(user_index)) {
    result = X_ERROR_NO_SUCH_USER;
  } else if (age_group_ptr) {
    *age_group_ptr = 2 /* XUSER_AGE_GROUP_ADULT */;
  }
  if (overlapped_ptr) {
    REX_KERNEL_STATE()->CompleteOverlappedImmediate(overlapped_ptr, result);
    return X_ERROR_IO_PENDING;
  }
  return result;
}

u32 XamUserAreUsersFriends_entry(u32 user_index, u32 unk1, u32 unk2, mapped_u32 out_value,
                                 u32 overlapped_ptr) {
  uint32_t are_friends = 0;
  X_RESULT result;

  if (user_index >= 4) {
    result = X_ERROR_INVALID_PARAMETER;
  } else {
    // Every local profile answers the same way: signed in, no friends list.
    const auto user_profile = REX_KERNEL_STATE()->user_profile(user_index);
    if (!user_profile) {
      result = X_ERROR_NO_SUCH_USER;
    } else if (user_profile->signin_state() == 0) {
      result = X_ERROR_NOT_LOGGED_ON;
    } else {
      are_friends = 0;
      result = X_ERROR_SUCCESS;
    }
  }

  if (out_value) {
    assert_true(!overlapped_ptr);
    *out_value = result == X_ERROR_SUCCESS ? are_friends : 0;
    return result;
  } else if (overlapped_ptr) {
    assert_true(!out_value);
    REX_KERNEL_STATE()->CompleteOverlappedImmediateEx(
        overlapped_ptr, result == X_ERROR_SUCCESS ? X_ERROR_SUCCESS : X_ERROR_FUNCTION_FAILED,
        X_HRESULT_FROM_WIN32(result), result == X_ERROR_SUCCESS ? are_friends : 0);
    return X_ERROR_IO_PENDING;
  } else {
    assert_always();
    return X_ERROR_INVALID_PARAMETER;
  }
}

u32 XamShowSigninUI_entry(u32 users_needed, u32 unk_mask) {
  // Mask values vary. Probably matching user types? Local/remote?
  // The UI has 1, 2, or 4 panes; reject invalid counts like the console API.
  if (users_needed != 1 && users_needed != 2 && users_needed != 4) {
    return X_ERROR_INVALID_PARAMETER;
  }

  // Offline profiles are configured before the guest starts. Report those
  // actual identities; this does not turn any local profile into a Live user.
  // XN_SYS_SIGNINCHANGED
  REX_KERNEL_STATE()->BroadcastNotification(0x0000000A, REX_KERNEL_STATE()->signed_in_user_mask());
  // Games seem to sit and loop until we trigger this notification:
  // XN_SYS_UI (off)
  REX_KERNEL_STATE()->BroadcastNotification(0x00000009, 0);
  return X_ERROR_SUCCESS;
}

// The title passes (user, users_needed, flags); we have no sign-in dialog, so it behaves like XamShowSigninUI.
u32 XamShowSigninUIp_entry(u32 user_index, u32 users_needed, u32 flags) {
  return XamShowSigninUI_entry(users_needed, flags);
}

// No profile flags are cached for the offline users.
u32 XamUserGetCachedUserFlags_entry(u32 user_index) {
  return 0;
}

// Offline profiles carry no flags (matches XamUserGetCachedUserFlags above); xenia reads them from the profile.
u32 XamUserGetUserFlags_entry(u32 user_index) { return 0; }
u32 XamUserGetUserFlagsFromXUID_entry(u64 xuid) { return 0; }

u32 XamUserGetOnlineLanguageFromXUID_entry(u64 xuid) { return REXCVAR_GET(user_language); }

// Offline profiles are never parental controlled.
u32 XamUserIsParentalControlled_entry(u32 user_index) { return 0; }

// Tenure data is not stored for local profiles, so a signed-in user reports tenure 0 with no milestone.
u32 XamUserGetUserTenure_entry(u32 user_index, mapped_u32 tenure_ptr, mapped_u32 milestone_ptr,
                               mapped_u64 milestone_date_ptr, u32 overlapped_ptr) {
  if (!REX_KERNEL_STATE()->user_profile(user_index)) return X_E_INVALIDARG;
  if (tenure_ptr) *tenure_ptr = 0;
  if (milestone_ptr) *milestone_ptr = 0;
  if (milestone_date_ptr) *milestone_date_ptr = 0;
  return X_E_SUCCESS;
}

// Kinect user binding does not exist here.
u32 XamUserNuiGetUserIndex_entry(u32 unk, mapped_u32 index_ptr) { return X_E_NO_SUCH_USER; }

u32 XamUserNuiGetUserIndexForSignin_entry(mapped_u32 index_ptr) {
  if (!index_ptr) return X_E_INVALIDARG;
  for (uint32_t i = 0; i < 4; ++i) {
    if (REX_KERNEL_STATE()->user_profile(i)) {
      *index_ptr = i;
      return X_E_SUCCESS;
    }
  }
  return X_ERROR_ACCESS_DENIED;
}

// TODO(gibbed): probably a FILETIME/LARGE_INTEGER, unknown currently
struct X_ACHIEVEMENT_UNLOCK_TIME {
  rex::be<uint32_t> unk_0;
  rex::be<uint32_t> unk_4;
};

struct X_ACHIEVEMENT_DETAILS {
  rex::be<uint32_t> id;
  rex::be<uint32_t> label_ptr;
  rex::be<uint32_t> description_ptr;
  rex::be<uint32_t> unachieved_ptr;
  rex::be<uint32_t> image_id;
  rex::be<uint32_t> gamerscore;
  X_ACHIEVEMENT_UNLOCK_TIME unlock_time;
  rex::be<uint32_t> flags;

  static const size_t kStringBufferSize = 464;
};
static_assert_size(X_ACHIEVEMENT_DETAILS, 36);

class XStaticAchievementEnumerator : public XEnumerator {
 public:
  struct AchievementDetails {
    uint32_t id;
    std::u16string label;
    std::u16string description;
    std::u16string unachieved;
    uint32_t image_id;
    uint32_t gamerscore;
    struct {
      uint32_t unk_0;
      uint32_t unk_4;
    } unlock_time;
    uint32_t flags;
  };

  XStaticAchievementEnumerator(KernelState* kernel_state, size_t items_per_enumerate,
                               uint32_t flags)
      : XEnumerator(kernel_state, items_per_enumerate,
                    sizeof(X_ACHIEVEMENT_DETAILS) +
                        (!!(flags & 7) ? X_ACHIEVEMENT_DETAILS::kStringBufferSize : 0)),
        flags_(flags) {}

  void AppendItem(AchievementDetails item) { items_.push_back(std::move(item)); }

  uint32_t WriteItems(uint32_t buffer_ptr, uint8_t* buffer_data, uint32_t* written_count) override {
    size_t count = std::min(items_.size() - current_item_, items_per_enumerate());
    if (!count) {
      return X_ERROR_NO_MORE_FILES;
    }

    size_t size = count * item_size();

    auto details = reinterpret_cast<X_ACHIEVEMENT_DETAILS*>(buffer_data);
    size_t string_offset = items_per_enumerate() * sizeof(X_ACHIEVEMENT_DETAILS);
    auto string_buffer =
        StringBuffer{buffer_ptr + static_cast<uint32_t>(string_offset), &buffer_data[string_offset],
                     count * X_ACHIEVEMENT_DETAILS::kStringBufferSize};
    for (size_t i = 0, o = current_item_; i < count; ++i, ++current_item_) {
      const auto& item = items_[current_item_];
      details[i].id = item.id;
      details[i].label_ptr = !!(flags_ & 1) ? AppendString(string_buffer, item.label) : 0;
      details[i].description_ptr =
          !!(flags_ & 2) ? AppendString(string_buffer, item.description) : 0;
      details[i].unachieved_ptr = !!(flags_ & 4) ? AppendString(string_buffer, item.unachieved) : 0;
      details[i].image_id = item.image_id;
      details[i].gamerscore = item.gamerscore;
      details[i].unlock_time.unk_0 = item.unlock_time.unk_0;
      details[i].unlock_time.unk_4 = item.unlock_time.unk_4;
      details[i].flags = item.flags;
    }

    if (written_count) {
      *written_count = static_cast<uint32_t>(count);
    }

    return X_ERROR_SUCCESS;
  }

 private:
  struct StringBuffer {
    uint32_t ptr;
    uint8_t* data;
    size_t remaining_bytes;
  };

  uint32_t AppendString(StringBuffer& sb, const std::u16string_view string) {
    size_t count = string.length() + 1;
    size_t size = count * sizeof(char16_t);
    if (size > sb.remaining_bytes) {
      assert_always();
      return 0;
    }
    auto ptr = sb.ptr;
    rex::string::copy_and_swap_truncating(reinterpret_cast<char16_t*>(sb.data), string, count);
    sb.ptr += static_cast<uint32_t>(size);
    sb.data += size;
    sb.remaining_bytes -= size;
    return ptr;
  }

 private:
  uint32_t flags_;
  std::vector<AchievementDetails> items_;
  size_t current_item_ = 0;
};

u32 XamUserCreateAchievementEnumerator_entry(u32 title_id, u32 user_index, u32 xuid, u32 flags,
                                             u32 offset, u32 count, mapped_u32 buffer_size_ptr,
                                             mapped_u32 handle_ptr) {
  if (!count || !buffer_size_ptr || !handle_ptr) {
    return X_ERROR_INVALID_PARAMETER;
  }

  if (user_index >= 4) {
    return X_ERROR_INVALID_PARAMETER;
  }

  size_t entry_size = sizeof(X_ACHIEVEMENT_DETAILS);
  if (flags & 7) {
    entry_size += X_ACHIEVEMENT_DETAILS::kStringBufferSize;
  }

  if (buffer_size_ptr) {
    *buffer_size_ptr = static_cast<uint32_t>(entry_size) * count;
  }

  auto e = object_ref<XStaticAchievementEnumerator>(
      new XStaticAchievementEnumerator(REX_KERNEL_STATE(), count, flags));
  auto result = e->Initialize(user_index, 0xFB, 0xB000A, 0xB000B, 0);
  if (XFAILED(result)) {
    return result;
  }

  // ACHIEVED | ACHIEVED_ONLINE flags the game checks to consider an achievement earned.
  constexpr uint32_t kAchievedFlags = 0x00030000;

  auto fill_unlock = [](XStaticAchievementEnumerator::AchievementDetails& item, uint32_t id,
                        const rex::system::KernelState* ks) {
    uint64_t ft = ks->GetAchievementUnlockTime(id);
    if (ft) {
      item.flags |= kAchievedFlags;
      item.unlock_time.unk_0 = static_cast<uint32_t>(ft & 0xFFFF'FFFF);
      item.unlock_time.unk_4 = static_cast<uint32_t>(ft >> 32);
    }
  };

  const auto* ks = REX_KERNEL_STATE();

  // Prefer the runtime store (populated from TOML or XDBF at boot) so that
  // dev-edited labels/descriptions are visible to the game's own queries.
  const auto store = ks->loaded_achievements();
  if (!store.empty()) {
    for (const auto& info : store) {
      auto item = XStaticAchievementEnumerator::AchievementDetails{
          info.id,
          rex::string::to_utf16(info.label),
          rex::string::to_utf16(info.description),
          rex::string::to_utf16(info.unachieved_description),
          info.image_id,
          info.gamerscore,
          {0, 0},
          info.flags};
      fill_unlock(item, info.id, ks);
      e->AppendItem(item);
    }
  } else {
    const util::XdbfGameData db = ks->title_xdbf();
    if (db.is_valid()) {
      const XLanguage language =
          db.GetExistingLanguage(static_cast<XLanguage>(REXCVAR_GET(user_language)));
      for (const util::XdbfAchievementTableEntry& entry : db.GetAchievements()) {
        auto item = XStaticAchievementEnumerator::AchievementDetails{
            entry.id,
            rex::string::to_utf16(db.GetStringTableEntry(language, entry.label_id)),
            rex::string::to_utf16(db.GetStringTableEntry(language, entry.description_id)),
            rex::string::to_utf16(db.GetStringTableEntry(language, entry.unachieved_id)),
            entry.image_id,
            entry.gamerscore,
            {0, 0},
            entry.flags};
        fill_unlock(item, entry.id, ks);
        e->AppendItem(item);
      }
    }
  }

  *handle_ptr = e->handle();
  return X_ERROR_SUCCESS;
}

// Offline: no Live stats service. Validates like the real call and returns an empty enumerator.
u32 XamUserCreateStatsEnumerator_entry(u32 title_id, u32 by_rank, u64 pivot, u32 row_count,
                                       u32 spec_count, mapped_void specs_ptr,
                                       mapped_u32 buffer_size_ptr, mapped_u32 handle_ptr) {
  constexpr u32 kMaxRows = 100, kMaxSpecs = 10, kAttrsInSpec = 64;
  constexpr u32 kSpecSize = 8 + kAttrsInSpec * 2, kResultsSize = 8, kViewSize = 16, kRowSize = 48,
                kColumnSize = 24;
  if (!row_count || row_count > kMaxRows || !spec_count || spec_count > kMaxSpecs || !specs_ptr ||
      !buffer_size_ptr || !handle_ptr) {
    return X_ERROR_INVALID_PARAMETER;
  }
  const uint8_t* specs = specs_ptr.as<const uint8_t*>();
  uint64_t buffer_size = kResultsSize;
  for (u32 i = 0; i < spec_count; ++i) {
    const u32 columns = *reinterpret_cast<const rex::be<uint32_t>*>(specs + size_t(i) * kSpecSize + 4);
    if (columns > kAttrsInSpec) return X_ERROR_INVALID_PARAMETER;
    buffer_size += kViewSize + uint64_t(row_count) * (kRowSize + columns * kColumnSize);
  }
  *buffer_size_ptr = static_cast<u32>(buffer_size);
  auto e = make_object<XStaticUntypedEnumerator>(REX_KERNEL_STATE(), 1, static_cast<size_t>(buffer_size));
  auto result = e->Initialize(0xFF, 0xFB, 0xB0023, 0xB0024, 0);
  if (XFAILED(result)) return result;
  *handle_ptr = e->handle();
  return X_ERROR_SUCCESS;
}

u32 XamParseGamerTileKey_entry(mapped_u32 key_ptr, mapped_u32 out1_ptr, mapped_u32 out2_ptr,
                               mapped_u32 out3_ptr) {
  *out1_ptr = 0xC0DE0001;
  *out2_ptr = 0xC0DE0002;
  *out3_ptr = 0xC0DE0003;
  return X_ERROR_SUCCESS;
}

u32 XamReadTileToTexture_entry(u32 unknown, u32 title_id, u64 tile_id, u32 user_index,
                               mapped_void buffer_ptr, u32 stride, u32 height, u32 overlapped_ptr) {
  // TODO(gibbed): unknown=0,2,3,9
  if (!tile_id) {
    return X_ERROR_INVALID_PARAMETER;
  }

  size_t size = size_t(stride) * size_t(height);
  std::memset(buffer_ptr, 0xFF, size);

  if (overlapped_ptr) {
    REX_KERNEL_STATE()->CompleteOverlappedImmediate(overlapped_ptr, X_ERROR_SUCCESS);
    return X_ERROR_IO_PENDING;
  }
  return X_ERROR_SUCCESS;
}

u32 XamWriteGamerTile_entry(u32 arg1, u32 arg2, u32 arg3, u32 arg4, u32 arg5, u32 overlapped_ptr) {
  if (overlapped_ptr) {
    REX_KERNEL_STATE()->CompleteOverlappedImmediate(overlapped_ptr, X_ERROR_SUCCESS);
    return X_ERROR_IO_PENDING;
  }
  return X_ERROR_SUCCESS;
}

u32 XamSessionCreateHandle_entry(mapped_u32 handle_ptr) {
  *handle_ptr = 0xCAFEDEAD;
  return X_ERROR_SUCCESS;
}

u32 XamSessionRefObjByHandle_entry(u32 handle, mapped_u32 obj_ptr) {
  assert_true(handle == 0xCAFEDEAD);
  // TODO(PermaNull): Implement this properly,
  // For the time being returning 0xDEADF00D will prevent crashing.
  *obj_ptr = 0xDEADF00D;
  return X_ERROR_SUCCESS;
}

}  // namespace xam
}  // namespace kernel
}  // namespace rex

REX_EXPORT(__imp__XamUserGetXUID, rex::kernel::xam::XamUserGetXUID_entry)
REX_EXPORT(__imp__XamUserGetSigninState, rex::kernel::xam::XamUserGetSigninState_entry)
REX_EXPORT(__imp__XamUserGetSigninInfo, rex::kernel::xam::XamUserGetSigninInfo_entry)
REX_EXPORT(__imp__XamUserGetName, rex::kernel::xam::XamUserGetName_entry)
REX_EXPORT(__imp__XamUserGetGamerTag, rex::kernel::xam::XamUserGetGamerTag_entry)
REX_EXPORT(__imp__XamUserReadProfileSettings, rex::kernel::xam::XamUserReadProfileSettings_entry)
REX_EXPORT(__imp__XamUserReadProfileSettingsEx,
           rex::kernel::xam::XamUserReadProfileSettingsEx_entry)
REX_EXPORT(__imp__XamUserWriteProfileSettings, rex::kernel::xam::XamUserWriteProfileSettings_entry)
REX_EXPORT(__imp__XamUserCheckPrivilege, rex::kernel::xam::XamUserCheckPrivilege_entry)
REX_EXPORT(__imp__XamUserContentRestrictionGetFlags,
           rex::kernel::xam::XamUserContentRestrictionGetFlags_entry)
REX_EXPORT(__imp__XamUserContentRestrictionGetRating,
           rex::kernel::xam::XamUserContentRestrictionGetRating_entry)
REX_EXPORT(__imp__XamUserContentRestrictionCheckAccess,
           rex::kernel::xam::XamUserContentRestrictionCheckAccess_entry)
REX_EXPORT(__imp__XamUserIsOnlineEnabled, rex::kernel::xam::XamUserIsOnlineEnabled_entry)
REX_EXPORT(__imp__XamUserGetMembershipTier, rex::kernel::xam::XamUserGetMembershipTier_entry)
REX_EXPORT(__imp__XamUserAreUsersFriends, rex::kernel::xam::XamUserAreUsersFriends_entry)
REX_EXPORT(__imp__XamShowSigninUI, rex::kernel::xam::XamShowSigninUI_entry)
REX_EXPORT(__imp__XamShowSigninUIp, rex::kernel::xam::XamShowSigninUIp_entry)
REX_EXPORT(__imp__XamUserGetCachedUserFlags, rex::kernel::xam::XamUserGetCachedUserFlags_entry)
REX_EXPORT(__imp__XamUserGetIndexFromXUID, rex::kernel::xam::XamUserGetIndexFromXUID_entry)
REX_EXPORT(__imp__XamUserGetMembershipTierFromXUID, rex::kernel::xam::XamUserGetMembershipTierFromXUID_entry)
REX_EXPORT(__imp__XamUserGetOnlineCountryFromXUID, rex::kernel::xam::XamUserGetOnlineCountryFromXUID_entry)
REX_EXPORT(__imp__XamUserIsGuest, rex::kernel::xam::XamUserIsGuest_entry)
REX_EXPORT(__imp__XamUserGetAgeGroup, rex::kernel::xam::XamUserGetAgeGroup_entry)
REX_EXPORT(__imp__XamUserCreateAchievementEnumerator,
           rex::kernel::xam::XamUserCreateAchievementEnumerator_entry)
REX_EXPORT(__imp__XamParseGamerTileKey, rex::kernel::xam::XamParseGamerTileKey_entry)
REX_EXPORT(__imp__XamReadTileToTexture, rex::kernel::xam::XamReadTileToTexture_entry)
REX_EXPORT(__imp__XamWriteGamerTile, rex::kernel::xam::XamWriteGamerTile_entry)
REX_EXPORT(__imp__XamSessionCreateHandle, rex::kernel::xam::XamSessionCreateHandle_entry)
REX_EXPORT(__imp__XamSessionRefObjByHandle, rex::kernel::xam::XamSessionRefObjByHandle_entry)

REX_EXPORT_QUIET_RETURN(__imp__XamUserAddRecentPlayer, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserAllowedToPostToSocialNetwork, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserCreateAvatarAssetEnumerator, 0x65B);
REX_EXPORT_STUB_RETURN(__imp__XamUserCreatePlayerEnumerator, 0x8007065B);
REX_EXPORT(__imp__XamUserCreateStatsEnumerator, rex::kernel::xam::XamUserCreateStatsEnumerator_entry)
REX_EXPORT_QUIET_RETURN(__imp__XamUserCreateTitlesPlayedEnumerator, 0x65B);
REX_EXPORT_QUIET_RETURN(__imp__XamUserFlushLogonQueue, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetAge, 0x65B);
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetDeviceId, 0x80004005);
REX_EXPORT(__imp__XamUserGetOnlineLanguageFromXUID, rex::kernel::xam::XamUserGetOnlineLanguageFromXUID_entry)
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetOnlineXUIDFromOfflineXUID, 0x65B);
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetReportingInfo, 0x65B);
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetRequestedUserIndexMask, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetSubscriptionType, 0x80004005);  // no reference; deliberate family default, behaviour unknown
REX_EXPORT(__imp__XamUserGetUserFlags, rex::kernel::xam::XamUserGetUserFlags_entry)
REX_EXPORT(__imp__XamUserGetUserFlagsFromXUID, rex::kernel::xam::XamUserGetUserFlagsFromXUID_entry)
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetUserIndexMask, 0x80004005);
REX_EXPORT(__imp__XamUserGetUserTenure, rex::kernel::xam::XamUserGetUserTenure_entry)
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetUsersMissingAvatars, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserGetXUIDForTFA, 0x65B);
REX_EXPORT_QUIET_RETURN(__imp__XamUserInvalidateProfileSetting, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserIsLogonPreviewModeEnabled, 0);
REX_EXPORT(__imp__XamUserIsParentalControlled, rex::kernel::xam::XamUserIsParentalControlled_entry)
REX_EXPORT_QUIET_RETURN(__imp__XamUserIsPartial, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserIsPartialProfile, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserIsUnsafeProgrammingAllowed, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserLockLogonPreviewMode, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserLogon, 0x80004005);  // no reference; deliberate family default, behaviour unknown
REX_EXPORT_QUIET_RETURN(__imp__XamUserLogonEx, 0x80004005);  // no reference; deliberate family default, behaviour unknown
REX_EXPORT_QUIET_RETURN(__imp__XamUserLookupDevice, 0x65B);
REX_EXPORT_QUIET_RETURN(__imp__XamUserNuiBind, 0x80004005);
REX_EXPORT_STUB_RETURN(__imp__XamUserNuiEnableBiometric, 0x80070057);  // canary: X_E_INVALIDARG
REX_EXPORT_STUB_RETURN(__imp__XamUserNuiGetEnrollmentIndex, 0x80070525);
REX_EXPORT(__imp__XamUserNuiGetUserIndex, rex::kernel::xam::XamUserNuiGetUserIndex_entry)
REX_EXPORT_QUIET_RETURN(__imp__XamUserNuiGetUserIndexForBind, 0x80004005);
REX_EXPORT(__imp__XamUserNuiGetUserIndexForSignin, rex::kernel::xam::XamUserNuiGetUserIndexForSignin_entry)
REX_EXPORT_QUIET_RETURN(__imp__XamUserNuiIsBiometricEnabled, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserNuiUnbind, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserOverrideBindingCallbacks, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserOverrideDeviceBindings, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserOverrideGlobalState, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserOverrideUserInfo, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserPrefetchProfileSettings, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserProfileSync, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserReadUserPreference, 0x80004005);  // no reference; deliberate family default, behaviour unknown
REX_EXPORT_QUIET_RETURN(__imp__XamUserResetSubscriptionType, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserUnlockLogonPreviewMode, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserUpdateRecentPlayer, 0x80004005);
REX_EXPORT_QUIET_RETURN(__imp__XamUserValidateAvatarManifest, 0);
REX_EXPORT_QUIET_RETURN(__imp__XamUserWriteUserPreference, 0x80004005);  // no reference; deliberate family default, behaviour unknown
REX_EXPORT_QUIET_RETURN(__imp__XamVerifyPasscode, 0x65B);
