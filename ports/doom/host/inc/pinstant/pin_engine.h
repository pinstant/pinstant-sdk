/* Host stand-in for pin_engine.h. Test harness only. */
#ifndef HOST_PIN_ENGINE_H
#define HOST_PIN_ENGINE_H
const struct pin_engine_launch *pin_engine_launch(void);
const char *pin_engine_content(int i);
#endif
