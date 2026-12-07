"""ADS-B aircraft list from a readsb/dump1090/tar1090 aircraft.json, drawn
as a radar on an LVGL page. See packages/aircraft.yaml."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["lvgl"]
AUTO_LOAD = ["json"]

adsb_ns = cg.esphome_ns.namespace("adsb")
ADSB = adsb_ns.class_("ADSB", cg.Component)

CONFIG_SCHEMA = cv.Schema({cv.GenerateID(): cv.declare_id(ADSB)}).extend(
    cv.COMPONENT_SCHEMA
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
