// units.js as shadelayout.js reads it, for shade-pages.js: the screen's size in screen px, set by the test
export let WIDTH = 1080;
export let HEIGHT = 2280;
export let SCREEN_W = 1080;
export let TABLET = false;

export function setScreen(width, height, tablet = false) {
    WIDTH = width;
    HEIGHT = height;
    SCREEN_W = Math.min(width, height);
    TABLET = tablet;
}
