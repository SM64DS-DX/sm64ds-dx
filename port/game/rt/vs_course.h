// What the other files use of vs_course.cpp: the two steps the frame runs.
#pragma once

namespace rt {
void vs_cave_step();    // the cavern as a VS course: everyone in on its floor, a fall below brought back
void vs_walls_step();   // an adventure map's VS walls and the caps put in
}
