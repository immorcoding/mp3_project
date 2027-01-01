/**
 * @file log_service_config.h
 * @brief Service_Log 静态消息块池深度。
 */

#ifndef LOG_SERVICE_CONFIG_H
#define LOG_SERVICE_CONFIG_H

/* log_service.h */
#define LOG_SERVICE_QUEUE_LENGTH  56U  /* 两个指针队列与消息池共用深度。换卡等原预算 34 行，Books 11 行，压力诊断 3 行，余 8 块。 */

#endif /* LOG_SERVICE_CONFIG_H */
