#include "options.h"

#include <SDL3/SDL.h>

#include "audio/nusound.h"
#include "frontend/menulink.h"
#include "frontend/video.h"
#include "gfx/fog.h"
#include "gpu.h"
#include "platform/audio.h"
#include "platform/input.h"
#include "platform/log.h"
#include "port/wide.h"

#define NV_OPTIONS_SAVE_MS 1000

extern volatile int Level, cutmovie;

static struct {
    NwSettings *settings, applied;
    const char *root;
    void (*set_size)(int size);
    int fog_kept;
    bool unsaved;
    uint64_t changed;
} nv_options = { .fog_kept = -1 };

/* What src/frontend/menulink.c asks of a PC's window and its pads. */
const NwMenuFacts *nw_video_facts(NwWindowMode mode, bool sizes)
{
    static NwMenuFacts facts;
    (void)mode, (void)sizes;
    return &facts;
}

void nw_input_listen(NwInputOwner who, NwInputListen what)
{
    (void)who, (void)what;
}

int nw_input_heard(NwInputOwner who)
{
    (void)who;
    return -1;
}

bool nw_input_has_pad(void)
{
    return true;
}

NwPromptStyle nw_input_pad_style(void)
{
    return NW_PROMPTS_PLAYSTATION;
}

static void nv_options_picture(const NwSettings *s)
{
    nw_wide_draw_distance(s->draw_distance);
    nw_fog_options(s->fog, true, true); /* the blur and the haze are not drawn here */
}

void nv_options_start(NwSettings *s, const char *root, void (*set_size)(int size))
{
    nv_options.settings = s;
    nv_options.applied = *s;
    nv_options.root = root;
    nv_options.set_size = set_size;
    nv_options_picture(s);
    nw_menulink_start(s, false);
}

static void nv_options_apply(const NwSettings *s, const NwSettings *was)
{
    nw_nusound_set_hardware_speed(s->hardware_speed);
    nw_audio_set_buses(s->master_volume, s->voice_volume);
    if (s->scale != was->scale) {
        nv_options.set_size(s->scale);
    }
    if (s->draw_distance != was->draw_distance || s->fog != was->fog) {
        nv_options_picture(s);
    }
    if (s->aspect != was->aspect || s->hud != was->hud) {
        nw_wide_request(s->aspect > 0.0f ? s->aspect : (float)NV_WIDTH / NV_HEIGHT, s->hud);
    }
}

static void nv_options_save(void)
{
    NwSettings stored = *nv_options.settings;
    if (nv_options.fog_kept >= 0) {
        stored.fog = nv_options.fog_kept;
    }
    if (!nw_settings_save(&stored, nv_options.root)) {
        nw_log_warn(NW_LOG_APP, "settings: not saved: %s", SDL_GetError());
    }
    nv_options.unsaved = false;
}

void nv_options_frame(void)
{
    const uint64_t now = SDL_GetTicks();
    NwSettings *s = nv_options.settings;
    nw_menulink_frame(now);
    nw_settings_level_fog(s, cutmovie == 0 ? -1 : Level, &nv_options.fog_kept);
    if (!nw_settings_equal(s, &nv_options.applied)) {
        nv_options_apply(s, &nv_options.applied);
        nv_options.unsaved = true;
        nv_options.changed = now;
    }
    if (!nw_settings_profile_equal(s, &nv_options.applied)) {
        NwProfile profile = nw_settings_profile(s);
        nw_profile_request(&profile);
    }
    nv_options.applied = *s;
    if (nv_options.unsaved && now - nv_options.changed >= NV_OPTIONS_SAVE_MS) {
        nv_options_save();
    }
}
