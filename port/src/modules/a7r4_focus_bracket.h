#ifndef A7R4_FOCUS_BRACKET_H
#define A7R4_FOCUS_BRACKET_H

/* 焦点包围（focus bracketing）配置与运行状态。
 *
 * 这个模块目前只维护菜单里的参数与“运行中/已停止”状态，
 * 不向相机发任何命令。等两条主线逆向完成后再在这里接上：
 *   1) 程序化快门（每张曝光触发）
 *   2) 机身驱动原厂镜头步进对焦（每张之间移动对焦位置）
 * 菜单（tab7 第 5 页）通过下面的 get/set/start/stop 接口读写。 */

#define A7R4_FBR_COUNT_MIN      3
#define A7R4_FBR_COUNT_MAX      30
#define A7R4_FBR_COUNT_DEFAULT  10
#define A7R4_FBR_COUNT_NUM      (A7R4_FBR_COUNT_MAX - A7R4_FBR_COUNT_MIN + 1)

#define A7R4_FBR_STEP_SMALL     0
#define A7R4_FBR_STEP_MEDIUM    1
#define A7R4_FBR_STEP_LARGE     2
#define A7R4_FBR_STEP_COUNT     3

#define A7R4_FBR_DIR_NEAR_FAR   0
#define A7R4_FBR_DIR_FAR_NEAR   1
#define A7R4_FBR_DIR_COUNT      2

/* 张数：直接返回/接受 3..30，越界夹紧 */
int  a7r4_fbr_get_count(void);
void a7r4_fbr_set_count(int n);

/* 步长：0=小 1=中 2=大 */
int  a7r4_fbr_get_step(void);
void a7r4_fbr_set_step(int s);

/* 方向：0=近→远 1=远→近 */
int  a7r4_fbr_get_dir(void);
void a7r4_fbr_set_dir(int d);

int  a7r4_fbr_is_running(void);
int  a7r4_fbr_shots_done(void);
void a7r4_fbr_start(void);
void a7r4_fbr_stop(void);
void a7r4_fbr_reset(void);
void a7r4_fbr_tick(void);

const char *a7r4_fbr_step_name(int s);
const char *a7r4_fbr_dir_name(int d);

#endif /* A7R4_FOCUS_BRACKET_H */