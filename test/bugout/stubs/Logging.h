#pragma once
template <typename... Args>
inline void noLog(Args&&...) {}
#define LOG_ERR(...) noLog(__VA_ARGS__)
#define LOG_INF(...) noLog(__VA_ARGS__)
#define LOG_DBG(...) noLog(__VA_ARGS__)
