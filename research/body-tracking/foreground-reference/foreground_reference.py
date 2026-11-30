"""Controlled-scene M2 reference, not an automatic human detector."""
from collections import deque
from enum import IntEnum
from math import isfinite


class PixelState(IntEnum):
    BACKGROUND = 0
    FOREGROUND = 1
    UNKNOWN = 2


def foreground_states(depth_mm, empty_depth_mm, width, height, *, margin_mm):
    """Compare aligned depth frames from the same stationary camera.

    Unknown means either sample is invalid or the scene became farther away.
    The 450..4500 mm policy is experimental; margin is supplied by the caller.
    """
    if (type(width) is not int or type(height) is not int or
            width <= 0 or height <= 0 or
            len(depth_mm) != width * height or len(empty_depth_mm) != width * height):
        raise ValueError("invalid frame dimensions")
    if not isfinite(margin_mm) or margin_mm < 0:
        raise ValueError("invalid margin")
    states = []
    for current, baseline in zip(depth_mm, empty_depth_mm):
        if not all(isfinite(d) and 450 <= d <= 4500 for d in (current, baseline)):
            states.append(PixelState.UNKNOWN)
        elif baseline - current > margin_mm:
            states.append(PixelState.FOREGROUND)
        elif current - baseline > margin_mm:
            states.append(PixelState.UNKNOWN)
        else:
            states.append(PixelState.BACKGROUND)
    return tuple(states)


def seeded_region(states, width, height, *, seed_xy):
    """Select the four-connected foreground component containing a known seed.

    The caller must supply the seed. It does not prove the component is human.
    Return a pixel-aligned Boolean mask, or None if the seed is not foreground.
    Unknown pixels are never traversed. Touching objects can merge.
    """
    if (type(width) is not int or type(height) is not int or
            width <= 0 or height <= 0 or len(states) != width * height):
        raise ValueError("invalid mask dimensions")
    if any(not isinstance(state, PixelState) for state in states):
        raise ValueError("invalid pixel state")
    x, y = seed_xy
    if type(x) is not int or type(y) is not int or not (0 <= x < width and 0 <= y < height):
        raise ValueError("seed outside image")
    seed = y * width + x
    if states[seed] != PixelState.FOREGROUND:
        return None
    mask = [False] * len(states)
    mask[seed] = True
    pending = deque([seed])
    while pending:
        i = pending.popleft()
        x, y = i % width, i // width
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if 0 <= nx < width and 0 <= ny < height:
                j = ny * width + nx
                if not mask[j] and states[j] == PixelState.FOREGROUND:
                    mask[j] = True
                    pending.append(j)
    return tuple(mask)
