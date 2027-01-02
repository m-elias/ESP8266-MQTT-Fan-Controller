// Home Assistant dashboard that lists every MQTT fan controller by itself.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Set-up: put this file in Home Assistant's /config/www/, add /local/farm-fans.js as a dashboard
// resource (JavaScript module), and make a dashboard whose whole configuration is:
//   strategy:
//     type: custom:farm-fans
//     badges: [sensor.outdoor_temperature]     # optional
// The page is built each time it's opened, from the fans Home Assistant knows (MQTT discovery, see
// firmware/fan_controller/ha_discovery.cpp). Set-up options (pins, calibration, start delay...)
// aren't shown: a fan's heading opens its device page, which has them.

const UID = /^farmfan_([0-9a-f]{4})_(.+)$/;

// {"3b02": {device, e: {fan: "fan.x", mode: "select.y", ...}}}
async function findFans(hass) {
  const list = await hass.callWS({ type: "config/entity_registry/list" });
  const fans = {};
  for (const x of list) {
    const m = x.platform === "mqtt" && UID.exec(x.unique_id);
    if (!m || x.disabled_by || x.hidden_by) continue;
    const f = (fans[m[1]] = fans[m[1]] || { device: x.device_id, e: {} });
    f.e[m[2]] = x.entity_id;
  }
  return fans;
}

const nameOf = (hass, f, id) => {
  const d = (hass.devices || {})[f.device] || {};
  return d.name_by_user || d.name || "fan-" + id;
};

function fanSection(hass, id, f) {
  const e = f.e;
  const hasSpeed = !!e.maxspddrying;             // only announced for a fan with speed control
  const inMode = (...state) => [{ condition: "state", entity: e.mode, state }];
  const number = (key, name, modes, columns = "full") =>
    e[key] && e.mode && {
      type: "tile", entity: e[key], name, visibility: inMode(...modes),
      features: [{ type: "numeric-input", style: "buttons" }], grid_options: { columns },
    };
  return {
    type: "grid",
    cards: [
      {
        type: "heading", heading: nameOf(hass, f, id), icon: "mdi:fan",
        tap_action: { action: "navigate", navigation_path: "/config/devices/device/" + f.device },
        badges: [e.status, e.kw].filter(Boolean).map((entity) => ({ type: "entity", entity })),
      },
      e.fan && {
        type: "tile", entity: e.fan, name: "Fan", grid_options: { columns: "full" },
        icon_tap_action: { action: "toggle" },
        features: hasSpeed ? [{ type: "toggle" }, { type: "fan-speed" }] : [{ type: "toggle" }],
      },
      e.mode && {
        type: "tile", entity: e.mode, name: "Mode", grid_options: { columns: "full" },
        features: [{ type: "select-options" }],
      },
      number("triggertemp", "Trigger temperature", ["Warming", "Cooling"]),
      number("dryingspdfactor", "Drying factor", ["Drying"]),
      number("minspddrying", "Lowest speed", ["Drying"], 6),
      number("maxspddrying", "Highest speed", ["Drying"], 6),
    ].filter(Boolean),
  };
}

class FarmFansStrategy extends HTMLElement {
  static async generate(config, hass) {
    const fans = await findFans(hass);
    const ids = Object.keys(fans).filter((id) => fans[id].e.fan)
      .sort((a, b) => nameOf(hass, fans[a], a).localeCompare(nameOf(hass, fans[b], b), undefined, { numeric: true }));
    const views = [{
      title: "Fans", path: "fans", icon: "mdi:fan", type: "sections", max_columns: 4,
      badges: (config.badges || []).filter((x) => hass.states[x]).map((entity) => ({ type: "entity", entity })),
      sections: ids.length ? ids.map((id) => fanSection(hass, id, fans[id])) : [{
        type: "grid", cards: [{ type: "markdown", content: "No fans found yet. A fan shows up here once it has connected to the broker." }],
      }],
    }];
    return { title: "Fans", views };
  }
}
if (!customElements.get("ll-strategy-dashboard-farm-fans"))
  customElements.define("ll-strategy-dashboard-farm-fans", FarmFansStrategy);

// Lists it under "Community dashboards" when adding a dashboard.
window.customStrategies = window.customStrategies || [];
window.customStrategies.push({
  type: "farm-fans", strategyType: "dashboard", name: "Farm fans",
  description: "Every MQTT fan controller, with its everyday settings. New fans show up by themselves.",
});
