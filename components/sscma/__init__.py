"""Camera on the SenseCAP Watcher's Himax WiseEye2 (HX6538) AI chip.

The Himax runs Seeed's SSCMA firmware and is driven with SSCMA AT commands
over SPI (see SSCMA-Micro docs/protocol and Seeed's sscma_client component,
both Apache-2.0). This driver only takes still JPEG pictures (AT+SAMPLE) and
offers them as an ESPHome camera entity; no on-chip models are used.
"""

from esphome import automation, pins
import esphome.codegen as cg
from esphome.components import spi
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.const import CONF_ID, CONF_RESET_PIN, CONF_TRIGGER_ID
from esphome.core.entity_helpers import setup_entity

DEPENDENCIES = ["esp32", "spi"]
AUTO_LOAD = ["camera", "json"]

CONF_SYNC_PIN = "sync_pin"
CONF_POWER_PIN = "power_pin"
CONF_SENSOR_OPTION = "sensor_option"
CONF_ON_IMAGE = "on_image"
CONF_ON_CAPTURE_ERROR = "on_capture_error"

camera_ns = cg.esphome_ns.namespace("camera")
Camera = camera_ns.class_("Camera", cg.EntityBase, cg.Component)

sscma_ns = cg.esphome_ns.namespace("sscma")
SSCMACamera = sscma_ns.class_("SSCMACamera", Camera, spi.SPIDevice)
ImageTrigger = sscma_ns.class_("ImageTrigger", automation.Trigger.template())
CaptureErrorTrigger = sscma_ns.class_(
    "CaptureErrorTrigger", automation.Trigger.template()
)

CONFIG_SCHEMA = (
    cv.ENTITY_BASE_SCHEMA.extend(
        {
            cv.GenerateID(): cv.declare_id(SSCMACamera),
            cv.Required(CONF_SYNC_PIN): pins.gpio_input_pin_schema,
            cv.Required(CONF_RESET_PIN): pins.gpio_output_pin_schema,
            cv.Optional(CONF_POWER_PIN): pins.gpio_output_pin_schema,
            # AT+SENSOR option (factory Himax firmware 2024.08.16):
            # 0 = 240x240, 1 = 416x416, 2 = 480x480, 3 = 640x480
            cv.Optional(CONF_SENSOR_OPTION, default=1): cv.int_range(min=0, max=3),
            cv.Optional(CONF_ON_IMAGE): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ImageTrigger)}
            ),
            cv.Optional(CONF_ON_CAPTURE_ERROR): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(CaptureErrorTrigger)}
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(spi.spi_device_schema(cs_pin_required=True, default_data_rate=12e6))
)



def _enable_lvgl_image(config):
    # draw_last() shows pictures with LVGL's image widget, which ESPHome only
    # compiles in when a YAML image widget uses it
    if "lvgl" in fv.full_config.get():
        from esphome.components.lvgl import defines as lvgl_df

        lvgl_df.add_lv_use("image")
    return config


FINAL_VALIDATE_SCHEMA = _enable_lvgl_image


async def to_code(config):
    cg.add_define("USE_CAMERA")  # the API lists the camera and serves its pictures
    var = cg.new_Pvariable(config[CONF_ID])
    await setup_entity(var, config, "camera")
    await cg.register_component(var, config)
    await spi.register_spi_device(var, config)
    cg.add(var.set_sync_pin(await cg.gpio_pin_expression(config[CONF_SYNC_PIN])))
    cg.add(var.set_reset_pin(await cg.gpio_pin_expression(config[CONF_RESET_PIN])))
    if CONF_POWER_PIN in config:
        cg.add(var.set_power_pin(await cg.gpio_pin_expression(config[CONF_POWER_PIN])))
    cg.add(var.set_sensor_option(config[CONF_SENSOR_OPTION]))
    for conf in config.get(CONF_ON_IMAGE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)
    for conf in config.get(CONF_ON_CAPTURE_ERROR, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)
