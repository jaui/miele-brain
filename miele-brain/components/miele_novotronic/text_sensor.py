from esphome import pins
import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_CLOCK_PIN,
    CONF_DATA_PIN,
    CONF_DEBOUNCE,
    CONF_ID,
    CONF_NUMBER,
    CONF_STATE,
)

CONF_LEFT_SELECT_PIN = "left_select_pin"
CONF_RIGHT_SELECT_PIN = "right_select_pin"
CONF_BUS_TIMEOUT = "bus_timeout"
CONF_TIME_LEFT = "time_left"
CONF_START_DELAY = "start_delay"

ICON = "mdi:washing-machine"

miele_novotronic_ns = cg.esphome_ns.namespace("miele_novotronic")
MieleNovotronic = miele_novotronic_ns.class_("MieleNovotronic", cg.Component)


def validate_interrupt_pin(value):
    value = pins.internal_gpio_input_pin_schema(value)
    if value[CONF_NUMBER] >= 16:
        raise cv.Invalid("GPIO16 does not support interrupts")
    return value


def validate_bus_timeout(value):
    if isinstance(value, str) and value.lower() == "never":
        return cv.positive_time_period_milliseconds("0ms")
    return cv.All(
        cv.positive_time_period_milliseconds,
        cv.Range(min=cv.TimePeriod(seconds=10), max=cv.TimePeriod(days=1)),
    )(value)


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(MieleNovotronic),
            cv.Optional(CONF_DATA_PIN, default="D5"): pins.internal_gpio_input_pin_schema,
            cv.Optional(CONF_CLOCK_PIN, default="D6"): validate_interrupt_pin,
            cv.Optional(CONF_LEFT_SELECT_PIN, default="D2"): validate_interrupt_pin,
            cv.Optional(CONF_RIGHT_SELECT_PIN, default="D1"): validate_interrupt_pin,
            cv.Optional(CONF_DEBOUNCE, default="2s"): cv.All(
                cv.positive_time_period_milliseconds,
                cv.Range(min=cv.TimePeriod(milliseconds=500), max=cv.TimePeriod(seconds=10)),
            ),
            cv.Optional(CONF_BUS_TIMEOUT, default="never"): validate_bus_timeout,
            cv.Optional(CONF_TIME_LEFT): text_sensor.text_sensor_schema(icon=ICON),
            cv.Optional(CONF_STATE): text_sensor.text_sensor_schema(icon=ICON),
            cv.Optional(CONF_START_DELAY): text_sensor.text_sensor_schema(icon=ICON),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp8266,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    for key, setter in (
        (CONF_DATA_PIN, var.set_data_pin),
        (CONF_CLOCK_PIN, var.set_clock_pin),
        (CONF_LEFT_SELECT_PIN, var.set_left_select_pin),
        (CONF_RIGHT_SELECT_PIN, var.set_right_select_pin),
    ):
        cg.add(setter(await cg.gpio_pin_expression(config[key])))

    cg.add(var.set_debounce(config[CONF_DEBOUNCE]))
    cg.add(var.set_bus_timeout(config[CONF_BUS_TIMEOUT]))

    for key, setter in (
        (CONF_TIME_LEFT, var.set_time_left_sensor),
        (CONF_STATE, var.set_state_sensor),
        (CONF_START_DELAY, var.set_start_delay_sensor),
    ):
        if key in config:
            cg.add(setter(await text_sensor.new_text_sensor(config[key])))
