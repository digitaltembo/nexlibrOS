#pragma once
inline void syncTestLog(const char*, const char*, ...) {}
#define LOG_ERR(...) syncTestLog(__VA_ARGS__)
#define LOG_DBG(...) syncTestLog(__VA_ARGS__)
#define LOG_INF(...) syncTestLog(__VA_ARGS__)
