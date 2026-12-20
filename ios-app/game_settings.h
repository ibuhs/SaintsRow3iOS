#pragma once

#import <UIKit/UIKit.h>

#include <string>
#include <vector>

void AppendGraphicsPreferences(std::vector<std::string>& arguments);
void ApplySavedFrameRate();  // the Frame Rate setting, at launch
UIView* CreateGameSettingsPanel(BOOL showHUD, void (^setHUDVisible)(BOOL), void (^close)(void));
