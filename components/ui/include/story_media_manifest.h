#pragma once

#include <stdbool.h>

#include "sdkconfig.h"
#include "animation_decoder.h"

#ifndef CONFIG_FAIRYTALE_ANIM_CFA_BOOK
#define CONFIG_FAIRYTALE_ANIM_CFA_BOOK 0
#endif

#ifndef CONFIG_FAIRYTALE_ANIM_CFA_BIRD
#define CONFIG_FAIRYTALE_ANIM_CFA_BIRD 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if CONFIG_FAIRYTALE_ANIM_CFA_BOOK
#define STORY_MEDIA_URI_BOOK_OPEN       "sd:/assets/book_open.cfa"
#define STORY_MEDIA_URI_BOOK_SWIPE      "sd:/assets/book_swipe.cfa"
#define STORY_MEDIA_URI_BOOK_CLOSE      "sd:/assets/book_close.cfa"
#else
#define STORY_MEDIA_URI_BOOK_OPEN       "sd:/assets/open-ezgif.gif"
#define STORY_MEDIA_URI_BOOK_SWIPE      "sd:/assets/swipe-ezgif.gif"
#define STORY_MEDIA_URI_BOOK_CLOSE      "sd:/assets/close-ezgif.gif"
#endif

#if CONFIG_FAIRYTALE_ANIM_CFA_BIRD
#define STORY_MEDIA_URI_BIRD_PRE_TALK   "sd:/assets/bird_talk_start.cfa"
#define STORY_MEDIA_URI_BIRD_TALK_LOOP  "sd:/assets/bird_talk.cfa"
#define STORY_MEDIA_URI_BIRD_IDLE       "sd:/assets/bird_idle.cfa"
#else
#define STORY_MEDIA_URI_BIRD_PRE_TALK   "sd:/assets/bird_start_talk.gif"
#define STORY_MEDIA_URI_BIRD_TALK_LOOP  "sd:/assets/bird_talk.gif"
#define STORY_MEDIA_URI_BIRD_IDLE       "sd:/assets/bird_idle.gif"
#endif

typedef enum
{
    STORY_MEDIA_ANIMATION_BOOK_OPEN = 0,
    STORY_MEDIA_ANIMATION_BOOK_SWIPE,
    STORY_MEDIA_ANIMATION_BOOK_CLOSE,
    STORY_MEDIA_ANIMATION_BIRD_PRE_TALK,
    STORY_MEDIA_ANIMATION_BIRD_TALK_LOOP,
    STORY_MEDIA_ANIMATION_BIRD_IDLE,
    STORY_MEDIA_ANIMATION_COUNT,
} story_media_animation_id_t;

typedef enum
{
    STORY_MEDIA_SFX_PAGE_TURN = 0,
    STORY_MEDIA_SFX_BOOK_OPEN,
    STORY_MEDIA_SFX_BOOK_CLOSE,
    STORY_MEDIA_SFX_COUNT,
} story_media_sfx_id_t;

const char *story_media_animation_uri(story_media_animation_id_t id);
animation_decoder_kind_t story_media_animation_kind(story_media_animation_id_t id);
bool story_media_animation_is_looping(story_media_animation_id_t id);
const char *story_media_sfx_uri(story_media_sfx_id_t id);

#ifdef __cplusplus
}
#endif
