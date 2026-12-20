#pragma once

namespace farui {

void start_app(); // first of all in the program: its windows are sharp at every scaling
int  run_app();   // until PostQuitMessage, whose exit code it returns

} // namespace farui
