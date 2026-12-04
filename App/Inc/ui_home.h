#ifndef __UI_HOME_H
#define __UI_HOME_H

/* Call once after LVGL/display initialization, from the UI task. */
void UI_Home_Create(void);

/* Refresh the existing objects from a node snapshot; UI task only. */
void UI_Home_Update(void);

#endif
