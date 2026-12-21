#include "py/runtime.h"

static const mp_rom_map_elem_t oled_module_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_oled) },
    { MP_ROM_QSTR(MP_QSTR_status), MP_ROM_QSTR(MP_QSTR_driver_port_in_progress) },
};
static MP_DEFINE_CONST_DICT(oled_module_globals, oled_module_globals_table);

const mp_obj_module_t oled_user_cmodule = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&oled_module_globals,
};

MP_REGISTER_MODULE(MP_QSTR_oled, oled_user_cmodule);
