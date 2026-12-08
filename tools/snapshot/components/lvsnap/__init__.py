# Throwaway: dump LVGL objects over the log (screenshots)
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components.lvgl import defines as lvgl_df

DEPENDENCIES = ["lvgl"]
CONFIG_SCHEMA = cv.Schema({})


def _final(config):
    lvgl_df.add_lv_use("snapshot")
    return config


FINAL_VALIDATE_SCHEMA = _final


async def to_code(config):
    cg.add_global(cg.RawStatement('#include "esphome/components/lvsnap/lvsnap.h"'))
