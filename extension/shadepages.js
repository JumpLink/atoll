// A phone's shade turned sideways is two pages side by side (shadelayout.js): the quick settings, which the pull opens
// on, and the notifications. A sideways swipe moves between them, following the finger: the page shown goes with it
// and the other comes in from the side the finger leaves, whichever way it goes. Let go past halfway, or flung that
// way, the other page settles; otherwise the one shown goes back. The shade's own state and its drawing are shade.js's;
// this is the arithmetic, which needs no shell.

export const QS_PAGE = 0;
export const NOTIFICATIONS_PAGE = 1;

// Where each page is across the screen, screen px: @page the one settled on, @drag how far it is dragged (a fraction
// of the width @width, the finger going right positive). The page not shown is null.
export function pageOffsets(page, drag, width) {
    const here = drag * width;
    const other = drag === 0 ? null : (drag - Math.sign(drag)) * width;
    return page === QS_PAGE ? {qs: here, notifications: other} : {qs: other, notifications: here};
}

// Where a drag let go at @drag with the finger at @velocity px/s (right positive) ends: 0, the page it started on,
// or 1 or -1, the other page, off to that side. A fling of @minFling or faster decides by its way; a slower one by how
// far the page went.
export function pageTarget(drag, velocity, minFling) {
    if (drag === 0)
        return 0;
    if (Math.abs(velocity) >= minFling)
        return Math.sign(velocity) === Math.sign(drag) ? Math.sign(drag) : 0;
    return Math.abs(drag) > 0.5 ? Math.sign(drag) : 0;
}

// The page settled on once a drag has ended at @target
export function pageAfter(page, target) {
    return target === 0 ? page : 1 - page;
}

// A turn with the shade open shows what it showed: from the pages to the upright column the quick settings page is
// the second pull (q 1) and the notifications the first (q 0); upright to sideways it is the quick settings page,
// where a pull opens it. @from: {pages, page, q} before the turn; @toPages: whether the layout after it has pages.
export function turnedState(from, toPages) {
    if (toPages)
        return {page: QS_PAGE, q: 0};
    if (from.pages)
        return {page: QS_PAGE, q: from.page === QS_PAGE ? 1 : 0};
    return {page: from.page, q: from.q};
}
