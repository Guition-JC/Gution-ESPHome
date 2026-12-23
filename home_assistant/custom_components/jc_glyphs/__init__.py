"""Provide on-demand LVGL glyphs over Home Assistant action responses."""

import asyncio
from pathlib import Path

try:
    import probatio as vol
except ImportError:  # HA versions using voluptuous
    import voluptuous as vol

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, ServiceCall, ServiceResponse, SupportsResponse
from homeassistant.exceptions import ConfigEntryError, ServiceValidationError
from homeassistant.helpers import config_validation as cv
from homeassistant.helpers.typing import ConfigType

from .renderer import Renderer, parse_request

DOMAIN = "jc_glyphs"
BUNDLED_FONT = Path(__file__).with_name("NotoSansCJK-Medium.ttc")
CONFIG_SCHEMA = vol.Schema(
    {
        vol.Optional(DOMAIN): {
            vol.Required("font"): cv.string,
            vol.Optional("index", default=0): cv.positive_int,
        }
    },
    extra=vol.ALLOW_EXTRA,
)
RENDER_SCHEMA = vol.Schema(
    {
        vol.Required("size"): cv.string,
        vol.Required("codes"): cv.string,
        vol.Required("ticket"): cv.string,
    }
)


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    """Keep existing YAML installs working without creating a duplicate service."""
    if DOMAIN in config and not hass.config_entries.async_entries(DOMAIN):
        options = config[DOMAIN]
        await _start(hass, hass.config.path(options["font"]), options["index"])
    return True


async def async_setup_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    """The bundled collection has Simplified Chinese at face index 2."""
    if hass.services.has_service(DOMAIN, "render"):
        raise ConfigEntryError("jc_glyphs.render is already registered")
    try:
        await _start(hass, str(BUNDLED_FONT), 2)
    except (OSError, ValueError) as err:
        raise ConfigEntryError(f"Cannot open bundled Noto Sans CJK font: {err}") from err
    return True


async def async_unload_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    hass.services.async_remove(DOMAIN, "render")
    return True


async def _start(hass: HomeAssistant, path: str, index: int) -> None:
    renderer = await hass.async_add_executor_job(Renderer, path, index)
    lock = asyncio.Lock()

    async def render(call: ServiceCall) -> ServiceResponse:
        try:
            size, codes, ticket = parse_request(**call.data)
        except ValueError as err:
            raise ServiceValidationError(str(err)) from err
        # Keep shared FreeType faces out of concurrent executor jobs.
        async with lock:
            glyphs = await hass.async_add_executor_job(renderer.render, size, codes)
        return {"ticket": ticket, "glyphs": glyphs}

    hass.services.async_register(
        DOMAIN, "render", render, schema=RENDER_SCHEMA, supports_response=SupportsResponse.ONLY
    )
