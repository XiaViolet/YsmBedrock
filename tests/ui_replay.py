"""Physical input locations for icon-only controls in the centered Java screens."""


def screen_point(x, y, width=640, height=360):
    # Coordinates are in the 920 x 540 design space at the default UI scale.
    scale = min(1, width / 920, height / 540)
    return ((width - 920 * scale) / 2 + x * scale,
            (height - 540 * scale) / 2 + y * scale)


# Centers of the controls from the main toolbar and preview page.
ICONS = {
    "info": (265, 168),
    "textures": (317, 168),
    "folder": (616, 166),
    "download": (636, 166),
    "settings": (656, 166),
    "reset_preview": (521, 162),
}
