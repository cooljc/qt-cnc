#pragma once

#include <QString>

// Human readable descriptions of Grbl / grblHAL error and alarm codes.
namespace GrblStrings {
QString error(int code);
QString alarm(int code);
}
