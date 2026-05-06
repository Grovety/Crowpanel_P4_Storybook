#include "story_media_manifest.h"

#include <stddef.h>

static const char *const s_animation_uris[STORY_MEDIA_ANIMATION_COUNT] = {
    [STORY_MEDIA_ANIMATION_BOOK_OPEN] = STORY_MEDIA_URI_BOOK_OPEN,
    [STORY_MEDIA_ANIMATION_BOOK_SWIPE] = STORY_MEDIA_URI_BOOK_SWIPE,
    [STORY_MEDIA_ANIMATION_BOOK_CLOSE] = STORY_MEDIA_URI_BOOK_CLOSE,
    [STORY_MEDIA_ANIMATION_BIRD_PRE_TALK] = STORY_MEDIA_URI_BIRD_PRE_TALK,
    [STORY_MEDIA_ANIMATION_BIRD_TALK_LOOP] = STORY_MEDIA_URI_BIRD_TALK_LOOP,
    [STORY_MEDIA_ANIMATION_BIRD_IDLE] = STORY_MEDIA_URI_BIRD_IDLE,
};

const char *story_media_animation_uri(story_media_animation_id_t id)
{
    if (id < 0 || id >= STORY_MEDIA_ANIMATION_COUNT) {
        return NULL;
    }

    return s_animation_uris[id];
}

animation_decoder_kind_t story_media_animation_kind(story_media_animation_id_t id)
{
    switch (id) {
    case STORY_MEDIA_ANIMATION_BOOK_OPEN:
    case STORY_MEDIA_ANIMATION_BOOK_SWIPE:
    case STORY_MEDIA_ANIMATION_BOOK_CLOSE:
#if CONFIG_FAIRYTALE_ANIM_CFA_BOOK
        return ANIMATION_DECODER_KIND_CFA;
#else
        return ANIMATION_DECODER_KIND_GIF;
#endif

    case STORY_MEDIA_ANIMATION_BIRD_PRE_TALK:
    case STORY_MEDIA_ANIMATION_BIRD_TALK_LOOP:
    case STORY_MEDIA_ANIMATION_BIRD_IDLE:
#if CONFIG_FAIRYTALE_ANIM_CFA_BIRD
        return ANIMATION_DECODER_KIND_CFA;
#else
        return ANIMATION_DECODER_KIND_GIF;
#endif

    default:
        break;
    }

    return ANIMATION_DECODER_KIND_GIF;
}

bool story_media_animation_is_looping(story_media_animation_id_t id)
{
    switch (id) {
    case STORY_MEDIA_ANIMATION_BIRD_TALK_LOOP:
    case STORY_MEDIA_ANIMATION_BIRD_IDLE:
        return true;

    case STORY_MEDIA_ANIMATION_BOOK_OPEN:
    case STORY_MEDIA_ANIMATION_BOOK_SWIPE:
    case STORY_MEDIA_ANIMATION_BOOK_CLOSE:
    case STORY_MEDIA_ANIMATION_BIRD_PRE_TALK:
    default:
        return false;
    }
}

const char *story_media_sfx_uri(story_media_sfx_id_t id)
{
    (void)id;
    return NULL;
}
