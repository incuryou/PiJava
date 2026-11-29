#pragma once
// Align menu submit with owner completion. A pending slot already holds one
// accepted menu frame. Replacing it (submit_latest_menu) only inflates the
// cancelled count and allocates another 1280x720 chrome snapshot; it cannot
// raise the completion rate if the owner is busy. Submit the next frame only
// after the owner has taken the previous one (pending is empty).
namespace menu_submit_policy {
inline bool should_submit(bool pending, bool accepting = true) {
    return accepting && !pending;
}
}
