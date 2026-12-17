/* Host stand-in for pin_engine.h. Test harness only. */
#ifndef HOST_PIN_ENGINE_H
#define HOST_PIN_ENGINE_H
const struct pin_engine_launch *pin_engine_launch(void);
const char *pin_engine_content(int i);
int pin_engine_setting_get(const char *id, char *buf, size_t len);
int pin_engine_setting_bool(const char *id, int def);
int pin_engine_setting_int(const char *id, int def);
int pin_engine_settings_changed(void);
#endif
