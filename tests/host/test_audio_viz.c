/* Music visualiser ABI layout (entry 151, rc18) and the optional wrapper. MIT. */
#include <assert.h>
#include <stddef.h>
#include <string.h>
#include <pinstant/pin_audio_viz.h>
const struct pin_abi *__pin_abi;
static int calls;
static int read_viz(struct pin_audio_viz *out)
{
    assert(out->size == 1072);
    memset(out->fft, 200, sizeof out->fft);
    out->flags = PIN_AUDIO_VIZ_PLAYING;
    calls++;
    return 0;
}
int main(void)
{
    struct pin_abi a = {0};
    struct pin_audio_viz v = {.size = sizeof v};
    assert(sizeof v == 1072 && sizeof a == 1232);
    assert(offsetof(struct pin_abi, audio_viz_read) == 16 + 8 * 151);
    assert(offsetof(struct pin_audio_viz, position_ms) == 16);
    assert(offsetof(struct pin_audio_viz, fft) == 32);
    assert(offsetof(struct pin_audio_viz, wave) == 32 + 512);
    assert(pin_audio_viz_read(&v) == PIN_E_NOSYS);           /* no table */
    __pin_abi = &a;
    a.size = 16 + 8 * 151;                                   /* an rc17 kernel: no entry 151 */
    a.audio_viz_read = read_viz;
    assert(pin_audio_viz_read(&v) == PIN_E_NOSYS && !calls);
    a.size = sizeof a;
    assert(pin_audio_viz_read(&v) == 0 && calls == 1 && v.fft[3] == 200 && v.flags == PIN_AUDIO_VIZ_PLAYING);
    return 0;
}
