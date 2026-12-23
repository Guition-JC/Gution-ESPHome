"""Set up the bundled SC font from Settings > Devices & services."""

from homeassistant import config_entries

from . import BUNDLED_FONT, DOMAIN, vol


class GlyphConfigFlow(config_entries.ConfigFlow, domain=DOMAIN):
    VERSION = 1

    async def async_step_user(self, user_input=None):
        if self._async_current_entries() or self.hass.services.has_service(DOMAIN, "render"):
            return self.async_abort(reason="already_configured")
        if not await self.hass.async_add_executor_job(BUNDLED_FONT.is_file):
            return self.async_abort(reason="font_missing")
        if user_input is None:
            return self.async_show_form(step_id="user", data_schema=vol.Schema({}))
        return self.async_create_entry(title="JC4848F540 Glyphs", data={})
