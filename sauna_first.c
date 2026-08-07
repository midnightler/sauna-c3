#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_sntp.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "driver/gpio.h"
#include "esp_spiffs.h"
#include <dirent.h>
#include "esp_ota_ops.h"


/* ----------------------- Константы ----------------------- */

#define TAG             "SAUNA"

/* Имя точки доступа в режиме настройки */
#define AP_SSID "hpLaserPrint47"
#define AP_PASS "112233445566"              /* открытая точка для простоты */
#define AP_MAX_CONN     2

/* IP-адрес точки доступа (стандартный для ESP) */
#define AP_IP           "192.168.4.1"

/* NVS namespace и ключи */
#define NVS_SPACE       "sn_cfg"
#define KEY_TZ          "tz"
#define KEY_SSID        "ssid"
#define KEY_PASS        "psswd"
#define KEY_NAME        "name"

/* Биты группы событий WiFi */
#define WIFI_CONNECTED_BIT  BIT0
#define WIFI_FAIL_BIT       BIT1

/* Таймаут попытки подключения к STA, мс */
#define WIFI_CONNECT_TIMEOUT_MS  20000

/* ----------------------- Глобальные переменные ----------------------- */

static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t       *s_ap_netif     = NULL;
static esp_netif_t       *s_sta_netif    = NULL;
static httpd_handle_t     server_httpd   = NULL;
static int                s_retry_num    = 0;

/* Флаги состояния */
static bool s_is_ap_mode        = false;   /* true - режим AP (настройка) */
static bool s_time_synced       = false;   /* время синхронизировано хотя бы раз */
int8_t rssi;
/* Текущие настройки (читаются из NVS) */
typedef struct {
    char tz[32];
    char ssid[33];
    char psswd[33];
    uint8_t wremya_d;
    uint8_t wremya_n;
    uint8_t temp_d;
    uint8_t temp_n;
    uint8_t wremya_s_on;
    uint8_t wremya_s_off;
	char vs_ip[16];
	char vs_nm[128];
    int radio;
} device_cfg_t;

static device_cfg_t main_cfg = {
    .tz = "OMST-6",
    .ssid = "",
    .psswd = "",
    .wremya_d = 6,
    .wremya_n = 18,
    .temp_d = 24,
    .temp_n = 22,
    .wremya_s_on = 9,    // время разрешения работы сауны
    .wremya_s_off = 22,  // время запрешения работы сауны
	.vs_ip = "",
	.vs_nm = "",
    .radio = 1,
};

// интерфейс
char* sauna_wkl_txt = "НЕТ"; // текст для подстановки на главную  sauna
char* sauna_wkl_clr = "yellow";// цвет для подстановки на главную  sauna
char* term_wkl_txt = ""; // текст для подстановки на главную
char* term_wkl_clr = "yellow";// цвет для подстановки на главную
char* term_rj_txt = "ОТКЛЮЧЕН"; // режим для подстановки на главную termostat
char* o_f = "ВЫКЛЮЧЕН";
char* o_n = "ВКЛЮЧЕН";
char* term_of = "ОТКЛЮЧЕН";
char* term_wr = "ПО ВРЕМЕНИ";
char* term_pst = "ПОСТОЯННО";
char* crl = "coral";
char* elw = "yellow";
char* ds = "disabled";
char* en = "";
char* bt_wkl = "";
char* bt_ust = "";
char* bt_dop = "";
char* term_err = "ОШИБКА ДАТЧИКА";
//uint8_t radio = 0;
//uint8_t wremya_d = 6; // время начала дневной
//uint8_t wremya_n = 18; // время начала ночной
//uint8_t temp_d = 240; // темп. дневная
//uint8_t temp_n = 220; // темп. ночная
bool rj_1 = 1; // номер чекбокса
bool rj_2 = 0;
bool rj_3 = 0;


// сауна c3
uint8_t shour_start = 0; // время (часы) включения 
uint8_t smin_start = 0;  //  минуты включения 
uint8_t shour_stop=0;  //  время (часы) выключения 
uint8_t smin_stop=0;   //  минуты выключения 
uint8_t flag_dop = 0; // кол-во доп. включений
uint8_t flag_zapret = 0; // всё, нельзя продлить
uint16_t timer_prodleniya = 0;  //  время, когда можно продлить (1 час)
bool flag_work = 0;   // флаг "сегодя включалось"
bool timer_on = 0;

// термостат (насос)
uint16_t tempSave=0;
uint16_t tempZal;
uint16_t vremia_oshibki=0;
bool flag_error = 0;
bool tmzone=0; //  день/ночь

//  GPIO
uint8_t sauna = 13; //номер гпио выход sauna
uint8_t nasos = 12; //номер гпио выход nasos
//индикаторы
uint8_t s_ledr = 1;  // номер GPIO красный св.д.
uint8_t s_ledb = 5;  // номер GPIO голубой св.д.
					  // 14+16 = зелёный св.д.
uint8_t n_ledr = 4;  // номер GPIO красный св.д.
uint8_t n_ledb = 10;   // номер GPIO голубой св.д.
					  // 15+2 = зелёный св.д.
// кнопки
uint8_t s_button = 2;  // номер GPIO кнопки сауны
uint8_t n_button = 3;  // номер GPIO кнопки насоса

int32_t tik_cod = 0;
bool sost_but = 1;
bool flag_press = 0;
uint16_t tik_but = 0; // считаю время нажатия
uint8_t flag_but = 0;
uint8_t short_press = 0;
uint8_t long_press = 0;
int8_t sclic = 0;
int8_t nclic = 0;
int8_t but_x = -1;
int8_t g_num[] = {2,3};
int8_t g_count = 2;

bool ntp_ok = 0;
bool flag_conf = 0;  // загрузили
uint8_t mysave = 0;

uint8_t loc_hour;
uint8_t loc_min;
uint8_t loc_sec;
uint32_t valdes1;
uint32_t valdes2;
int8_t rssi;
/* ---------------- Прототипы ---------------- */

void set_r();
//static esp_err_t nvs_save(const device_cfg_t *c);
//static void      apply_tz(const char *tz);

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data);
static esp_err_t wifi_start_ap(void);
static esp_err_t wifi_start_sta(void);
static esp_err_t httpd_start_server(void);
static void ntp_init(void);
static void time_sync_cb(struct timeval *tv);
static void dns_server_task(void *arg);
void	get_wifi_signal_strength();
//static esp_err_t uri_query_get(const char *uri, char *key, char *val, size_t val_sz);

// GPIO 
static void init_gpio(void){
	gpio_config_t io_conf = {};

	// Настройка выходных пинов
    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.mode = GPIO_MODE_INPUT_OUTPUT;
    io_conf.pin_bit_mask = ((1ULL << sauna) |
							(1ULL << nasos) |
							(1ULL << s_ledr) |
							(1ULL << s_ledb) |
							(1ULL << n_ledr) |
							(1ULL << n_ledb));
    io_conf.pull_down_en = 0;
    io_conf.pull_up_en = 0;
    gpio_config(&io_conf);
	
	    // Настройка входных пинов
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pin_bit_mask = ((1ULL << s_button) | (1ULL << n_button));
    io_conf.pull_up_en = 1;      // Подтяжка к питанию
    io_conf.pull_down_en = 0;
    gpio_config(&io_conf);
    // Начальное состояние выходов
    gpio_set_level(sauna, 0);
	gpio_set_level(nasos, 0);
	gpio_set_level(s_ledr, 0);
	gpio_set_level(s_ledb, 0);
	gpio_set_level(n_ledr, 0);
	gpio_set_level(n_ledb, 0);
    gpio_set_level(s_button, 1);
    gpio_set_level(n_button, 1);
    ESP_LOGI(TAG, "GPIO initialized");
}

/* ----------------------- NVS ----------------------- */
/* Инициализация NVS. Если флеш повреждён — стираем. */
static esp_err_t nvs_init_storage(void){
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

/* Загрузка конфигурации из NVS. Возвращает true, если SSID задан. */
esp_err_t nvs_load(const char* space_name, const char* key, void* dest){
    esp_err_t ret = ESP_ERR_INVALID_ARG;
    nvs_handle my_handle;
    size_t required_size = 0;
    ret = nvs_open(space_name, NVS_READWRITE, &my_handle);
    ret = nvs_get_blob(my_handle, key, NULL, &required_size);
    if (required_size == 0) {
        ESP_LOGW("NVS", "the target [ %s ] you want to load has never been saved", key);
        ret = ESP_FAIL;
//        goto LOAD_FINISH;
    }
    ret = nvs_get_blob(my_handle, key, dest, &required_size);
//  LOAD_FINISH:
    nvs_close(my_handle);
//  OPEN_FAIL:
    return ret;
}



/* Сохранение конфигурации в NVS. */
//							куда,				ключ,		значение,		размер
esp_err_t nvs_save(const char* conf_space, const char* key, void *param, uint16_t len){
	esp_err_t err = ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    ESP_ERROR_CHECK(nvs_open(conf_space, NVS_READWRITE, &h));
	ESP_ERROR_CHECK(nvs_set_blob(h, key, param, len));
    err = nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "NVS: key - %s; param - %s;", key, param);
    return err;
}
// **<<<<<<<< ФУНКЦИИ ДЛЯ РАБОТЫ С NVS ********

typedef struct {
    uint8_t hour;
    uint8_t min;
    uint8_t sec;
    uint8_t mday;
} time_local_t;

// Глобальная переменная для времени
time_local_t time_loc = {0}; // time_loc.hour
//периодический таймер, который проверяет время каждую секунду:
void second_timer_callback(void *arg) {
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);
    time_loc.hour = timeinfo.tm_hour;
    time_loc.min = timeinfo.tm_min;
    time_loc.sec = timeinfo.tm_sec;
    time_loc.mday = timeinfo.tm_mday;
}


void set_r(){
    if(main_cfg.radio == 1){ rj_1 = 1; rj_2 = 0; rj_3 = 0; }
    if(main_cfg.radio == 2){ rj_1 = 0; rj_2 = 1; rj_3 = 0; }
    if(main_cfg.radio == 3){ rj_1 = 0; rj_2 = 0; rj_3 = 1; }
}

//  загружаем из NVS
void	load_conf(){
	
	nvs_load(NVS_SPACE,"ssid", &main_cfg.ssid);
	nvs_load(NVS_SPACE,"psswd", &main_cfg.psswd);
	nvs_load(NVS_SPACE,"wremya_d",&main_cfg.wremya_d);
	nvs_load(NVS_SPACE,"wremya_n",&main_cfg.wremya_n);
	nvs_load(NVS_SPACE,"temp_d",&main_cfg.temp_d);
	nvs_load(NVS_SPACE,"temp_n",&main_cfg.temp_n);
	nvs_load(NVS_SPACE,"wremya_s_on",&main_cfg.wremya_s_on);
	nvs_load(NVS_SPACE,"wremya_s_off",&main_cfg.wremya_s_off);
	nvs_load(NVS_SPACE,"vs_ip",&main_cfg.vs_ip);
	nvs_load(NVS_SPACE,"vs_nm",&main_cfg.vs_nm);
	nvs_load(NVS_SPACE,"radio",&main_cfg.radio);
	set_r();
	if(strlen(main_cfg.ssid) > 0){
		flag_conf = 1;  // загрузили
	}
//ESP_LOGI(TAG, "Конфигурация загруженна. SSID = %s  flag_conf = %d",main_cfg.ssid,flag_conf);
		}


void read_but();

void button_timer_callback(){
	if (flag_press != 1){
for (int i = 0; i < g_count; i++){
	if (gpio_get_level(g_num[i]) == 0){
		but_x = g_num[i];
	flag_press = 1;
			}
		}
	}
	if (flag_press == 1){read_but();}
	
	if (gpio_get_level(s_ledb)==1 && gpio_get_level(s_ledr) ==0){
			tik_cod ++;
		if(tik_cod >= 500){
		gpio_set_level(s_ledb,0);
		tik_cod = 0;
			}
		}
	}

void read_but(){
		if (gpio_get_level(but_x) != sost_but){//ловлю изменение гпио
		flag_but ++;
		sost_but = gpio_get_level(but_x);//запоминаю состояние гпио
			}
	if (flag_but == 1 && sost_but == 0 && tik_but < 2000){//если нажата кнопка, считаю время нажатия
		tik_but ++;
			if(tik_but == 2000){// больше 2сек - то это длинное нажатие
		long_press = but_x;// перекладываем для обработки в основном цикле
		if (but_x == s_button){
		gpio_set_level(s_ledb,1);
				}
			}
		}
	if (flag_but > 1){//если дребезг или отпустили кнопку
		if(sost_but == 1){//если кнопка отпущена 
			if(tik_but > 15 && tik_but < 1200)//если время нажатия больше 15мс и меньше 1,5сек
			{//то это короткое нажатие
		short_press = but_x;// перекладываем для обработки в основном цикле
			}
		}
		tik_but = 0;//если меньше 15 мс , значит это дребезг
		flag_but = 0;//обнуляем переменные
		flag_press = 0;
		but_x = -1;
			}
		}



static void sauna_task(void *arg){
    while(1) {

	    tempZal = 235;// vsens[0][0];//датчик температуры dsw1 (делить на 100)

//  обработчик кнопок   
	if ( short_press == s_button ){ // ловим физ. кнопку "сауна"
	sclic++;
	if (sclic > 3){ sclic = 0 ; }//закольцовка нажатий 
		short_press = 0;
	if ( sclic == 1 ){ valdes1 =  1; }
	if ( sclic == 2 ){ valdes1 = 20; }
	if ( sclic == 3 ){ valdes1 = 20; }
			}
	if ( long_press == s_button ){ valdes1 = 100; 	long_press = 0; }
	
		if ( short_press == n_button ){// ловим физ. кнопку "насос" - ручной
		nclic++;
	if ( 1 < nclic ){ nclic = 0; }  //закольцовка нажатий 
		short_press = 0;
		if ( nclic == 1 ){ main_cfg.radio = 3; }
		else{ nvs_load(NVS_SPACE,"radio",&main_cfg.radio); }
		set_r();
		}
	if ( long_press == n_button ){// ловим физ. кнопку "насос" - режим
		main_cfg.radio++;
		if (main_cfg.radio > 3){ main_cfg.radio = 1;}  //закольцовка нажатий  
		long_press = 0;
		}
	///////// >>>> termostat begin
    tempSave = tempZal;  //временно
//    if ( tempZal != 0 && tempZal != 850 && tempZal != 2550 ) { // ошибка ds18b20
/*
    if ((vsensflags[0][0]&31)!=13){ // ошибка vsens  errno=113
        tempSave = tempZal;
		if (vremia_oshibki > 0){
        flag_error = 0;
        vremia_oshibki = 0;
			}
		}else {
        vremia_oshibki++ ; 
    if ( 600 <= vremia_oshibki ){ //если датчик оборвало, работаем 10 минут по сохраненному значению
        flag_error = 1; //если не восстановится, отключаемся
			} 
		}
*/
    if ( main_cfg.wremya_d < main_cfg.wremya_n ) {
        if ( main_cfg.wremya_d <= time_loc.hour && time_loc.hour < main_cfg.wremya_n ) {
            tmzone = 0 ; //день
        } else { 
            tmzone =1 ; //ночь
        }
    }
	
		    if (ntp_ok == 0){
	    if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED){ // Ждём синхронизации
		ntp_ok = 1;		//время полученно
		if (gpio_get_level(s_ledr)==1){
		gpio_set_level(s_ledr,0);
				}
		    }
		}
			if (ntp_ok == 1){
	if (flag_error == 0){  // ЕСЛИ НЕТ ОШИБКИ
///	индикация
		if ( rj_1 == 1 && (gpio_get_level(n_ledr) != 0 || gpio_get_level(n_ledb) != 0 )){ //выкл постоянно
		gpio_set_level(n_ledr,0);
		gpio_set_level(n_ledb,0);
		}
		if ( rj_2 == 1 && (gpio_get_level(n_ledr) != 1 || gpio_get_level(n_ledb) != 1 )){ //термостат по времени (зелёный)
		gpio_set_level(n_ledr,1);
		gpio_set_level(n_ledb,1);
		}
		if ( rj_3 == 1 && (gpio_get_level(n_ledr) != 1 || gpio_get_level(n_ledb) != 0 )){ //термостат постоянно по дневной (красный)
		gpio_set_level(n_ledr,1);
		gpio_set_level(n_ledb,0);
		}
		if (rj_2 == 1 && term_rj_txt != term_wr){
		term_rj_txt = term_wr;
		}
		if (rj_3 == 1 && term_rj_txt != term_pst){
		term_rj_txt = term_pst;
		}
///	индикация
	
		if (rj_1 == 1 && gpio_get_level(nasos) != 0 ){ //выкл постоянно
		gpio_set_level(nasos,0);
		gpio_set_level(n_ledr,0);
		gpio_set_level(n_ledb,0);
		term_rj_txt = o_f;
		term_wkl_txt = o_f;
		term_wkl_clr = elw;
		}
		if ((rj_2 == 1 && tmzone == 0) || ( rj_3 == 1 )){ //термостат по времени день или постоянно по дневной температуре
		if (gpio_get_level(nasos) == 1 && tempSave > main_cfg.temp_d){ 
		gpio_set_level(nasos,0);
		term_wkl_txt = o_f;
		term_wkl_clr = elw;
        }
		if (gpio_get_level(nasos) == 0 && tempSave < (main_cfg.temp_d-3)){
		gpio_set_level(nasos,1);
		term_wkl_txt = o_n;
		term_wkl_clr = crl;
            } 
    } //  день
		if (rj_2 == 1 &&  tmzone == 1 ){ //термостат по времени ночь
		if (gpio_get_level(nasos) == 1 && tempSave > main_cfg.temp_n){
		gpio_set_level(nasos,0);
		term_wkl_txt = o_f;
		term_wkl_clr = elw;
        }
        if (gpio_get_level(nasos) == 0 && tempSave < (main_cfg.temp_n-3)){
		gpio_set_level(nasos,1);
		term_wkl_txt = o_n;
		term_wkl_clr = crl;
					} 
				} //термостат по времени ночь
			}else{//  ошибка
		if (term_rj_txt != term_err){
		gpio_set_level(nasos,0);
		gpio_set_level(n_ledb,0);
		term_rj_txt = "ОШИБКА ДАТЧИКА";
		term_wkl_txt = o_f;
		term_wkl_clr = crl;
		}
		if (gpio_get_level(n_ledb)==1){ // мигаем синим
		gpio_set_level(n_ledb,0);
		}
		if (gpio_get_level(n_ledb)==0){
// Неблокирующая функция 
	uint32_t led_tm = esp_timer_get_time() / 1000; // в миллисекундах
	if (((esp_timer_get_time() / 1000) - led_tm) >= (3000)) {
    gpio_set_level(n_ledb,1);
	led_tm = 0;
		}
	}
		}  //  ошибка
   ///////<<<< termostat end
    ///////////////  sauna begin 
	if ((time_loc.hour == main_cfg.wremya_s_on) && (time_loc.min == 0) && flag_work != 0){// сброс по утру
              valdes1 = 0;
		flag_dop = 0;
		flag_work = 0;
		flag_zapret = 0;
		timer_on = 0;
		timer_prodleniya = 0;
		shour_start = 0;
		smin_start = 0;
		shour_stop = 0;
		smin_stop = 0;
		bt_wkl = en;
		bt_ust = en;
		bt_dop = ds;
		}
     if ((flag_work == 0) && (gpio_get_level(sauna) == 1)){
		gpio_set_level(sauna,0); // сброс джет запроса
		}
          if ((main_cfg.wremya_s_on <= time_loc.hour) && (time_loc.hour < main_cfg.wremya_s_off)){  // можно включать >>  
     if ((flag_work == 0) && (0 < valdes1 && valdes1 <= 3) && shour_stop == 0 && smin_stop == 0) //проверка - сегодня не включалась
	   {// >>>>> включить сейчас 
	   
	   if (valdes1 == 1){ 
		shour_start = time_loc.hour;
		smin_start = time_loc.min;
		if(time_loc.min >= 30)  {   //  вкл. на 1ч.30мин.
        shour_stop = (time_loc.hour + 2);
		smin_stop = (time_loc.min - 30);
		  } else {
		shour_stop = (time_loc.hour + 1);
		smin_stop = (time_loc.min + 30);
			}
		}
           if (valdes1 == 2) {  //  вкл. на 2ч.
		shour_start = time_loc.hour;
		smin_start = time_loc.min;
        shour_stop  = (time_loc.hour + 2);
		smin_stop = time_loc.min;
                   }
	   if (valdes1 == 3){ 
		shour_start = time_loc.hour;
		smin_start = time_loc.min;
		if(time_loc.min >= 30)  {   //  вкл. на 2ч.30мин.
		shour_stop = (time_loc.hour + 3);
		smin_stop = (time_loc.min - 30);
		  } else {
		shour_stop = (time_loc.hour + 2);
		smin_stop = (time_loc.min + 30);
			}
		}
		gpio_set_level(sauna,1);
                flag_work = 1;
                valdes1 = 0;
		gpio_set_level(s_ledr,1);
		gpio_set_level(s_ledb,0);
		sauna_wkl_txt = o_n;
		sauna_wkl_clr = crl;
		bt_wkl = ds;
		bt_ust = ds;
		bt_dop = en;
                   }// <<<<< включить сейчас
	   // >>>>>  установка времени готовности сауны
	   if ((flag_work == 0) && (100 < valdes1 && valdes1 <= 2255)){ // вызов + проверка - сегодня не включалась
	   shour_stop = valdes1/100;
	   smin_stop = valdes1%100;
	   valdes1 = 0;
		}
           if (valdes1 == 1 && shour_stop != 0){  //  вкл. на 1ч30м.
	   if (smin_stop < 30){
		shour_start = (shour_stop - 2);
		smin_start = (smin_stop + 30);
                   }else{
		shour_start = (shour_stop - 1);
		smin_start = (smin_stop - 30);
                   }
		   }
	   if (valdes1 == 2 && shour_stop != 0){ //  вкл. на 2ч.
		shour_start = (shour_stop - 2);
		smin_start = smin_stop;	
		}
       if (valdes1 == 3 && shour_stop != 0){ //  вкл. на 2ч30м.
		if (smin_stop < 30){ 
		shour_start = (shour_stop - 3);
		smin_start = (smin_stop + 30);
                   }else{
		shour_start = (shour_stop - 2);
		smin_start = (smin_stop - 30);
                   }
		   }
	   if ((shour_start >= main_cfg.wremya_s_on) && (shour_start < main_cfg.wremya_s_off) && flag_work == 0){ //проверка - вр. готовности < время запрета
	     // alert ?
	   // здесь код провекрки - не поздно?
		flag_work = 1; // если можно ставим флаг и ждём время
		valdes1 = 0;
		bt_wkl = ds;
		bt_ust = ds;
		bt_dop = ds;
	   }
 // <<<<< установка времени готовности сауны
	if ((flag_work == 1) && (time_loc.hour <= shour_start) && (time_loc.min < smin_start)){// если стоит флаг - ждём время и мигаем св.диодом
		if (gpio_get_level(s_ledb)==1){
		gpio_set_level(s_ledb,0);
		}
		if (gpio_get_level(s_ledb)==0){
// Неблокирующая функция 
	uint32_t led_tm = esp_timer_get_time() / 1000; // в миллисекундах
	if (((esp_timer_get_time() / 1000) - led_tm) >= (3000)) {
    gpio_set_level(s_ledb,1);
	led_tm = 0;
		}
	}
			
			
		}
		
	if ((flag_work == 1) && (gpio_get_level(sauna)==0) && (time_loc.hour == shour_start) && (time_loc.min == smin_start)){  // если стоит флаг - ждём время и включаем
		gpio_set_level(sauna,1);
                valdes1 = 0;
		gpio_set_level(s_ledr,1);
		gpio_set_level(s_ledb,0);
		sauna_wkl_txt = o_n;
		sauna_wkl_clr = crl;
		bt_wkl = ds;
		bt_ust = ds;
		bt_dop = en;
		}

	   // >>>> доп. время
	if ((flag_work == 1) && ((valdes1 == 20) || (valdes1 == 30)) && (flag_dop < 2) && (flag_zapret == 0)){// добавляем доп. время
		if ((time_loc.hour < shour_stop) || ((time_loc.hour == shour_stop) && (time_loc.min < smin_stop))){// ещё включена
		if ((smin_stop + valdes1) < 60){
		smin_stop = (smin_stop + valdes1);
			}else{
		shour_stop = (shour_stop + 1);
		smin_stop = (valdes1 + smin_stop - 60);
			}
		}else{// если уже отключилась
		if ((time_loc.min + valdes1) >= 60){
         shour_stop = (time_loc.hour + 1);
		smin_stop = (valdes1 + time_loc.min - 60);
		}else{
		shour_stop = time_loc.hour;
		smin_stop = (time_loc.min + valdes1);
			}
		}
              gpio_set_level(sauna,1);
		flag_dop++;
		timer_on = 0;
                 valdes1 = 0;
		gpio_set_level(s_ledr,1);
		gpio_set_level(s_ledb,0);
		sauna_wkl_txt = o_n;
		sauna_wkl_clr = crl;
			} // <<< доп. время
	      }  // <<< можно включать
	      if (flag_dop == 2){
	      bt_dop = ds;
	      }
	  /// выключение >>>
	  if ((gpio_get_level(sauna) == 1) && (shour_stop <= time_loc.hour) && (smin_stop <= time_loc.min )){ //если вкл., и если время вышло
		gpio_set_level(sauna,0); // если вкл., и время больше, и доп.время -0, то выключаем
		gpio_set_level(s_ledr,1);
		gpio_set_level(s_ledb,1);
		timer_on = 1;
		sauna_wkl_txt = o_f;
		sauna_wkl_clr = elw;
		} // <<< выключение 
		if ((valdes1 == 100) && (flag_work == 1)){// выключаем кнопкой
		flag_zapret++;
		valdes1 = 0;
		if (flag_zapret > 3){ // + три нажатия - снять запрет
		flag_zapret = 0;
		 }
		}
		 if (flag_zapret > 0){ // выключаем кнопкой
		gpio_set_level(sauna,0);
		gpio_set_level(s_ledr,0);
		gpio_set_level(s_ledb,0);
		sauna_wkl_txt = o_f;
		sauna_wkl_clr = elw;
		}
	  if ((timer_on == 1) && (flag_work == 1) && (flag_zapret == 0)){// доп. таймер
                  timer_prodleniya++;
              if (timer_prodleniya>=3600){ // пока тикает - можно продлить
                   flag_zapret = 1;
                           }  // досчитал -> на сегодня хватит
                  } // <<< время, когда можно продлить
   //////  sauna end
		}else{ // нет времени

		if (gpio_get_level(sauna) == 1){
		gpio_set_level(sauna,0);
		gpio_set_level(s_ledb,0);
			}
		if (gpio_get_level(nasos) == 1){
		gpio_set_level(nasos,0);
			}
/*
		if (gpio_get_level(s_ledr)==1){// моргаем красным
		gpio_set_level(s_ledr,0);
		}
			printf("led_tm11111111 = %d \n ", led_tm);
		if (gpio_get_level(s_ledr)==0 && led_tm == 0){// Неблокирующая функция 
	led_tm = esp_timer_get_time() / 1000; // в миллисекундах
	printf("led_tm = %d \n s_ledr = %d \n", led_tm,gpio_get_level(s_ledr));
	if (((esp_timer_get_time() / 1000) - led_tm) >= (3000)) {
    gpio_set_level(s_ledr,1);
	led_tm = 0;
			}
		}
*/
	}
  ///   отладка

//	  printf("flag_error = %d \n", flag_error);
//	  printf("vremia_oshibki = %d \n", vremia_oshibki);

		
        vTaskDelay(pdMS_TO_TICKS(500));
		}
	}

/* ----------------------- WiFi ----------------------- */
/* Обработчик событий WiFi. */
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data){
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        /* Пытаемся переподключиться, но не бесконечно. */
        if (s_retry_num < 10) {
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGI(TAG, "STA: повторное подключение (%d)", s_retry_num);
        } else {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
            ESP_LOGW(TAG, "STA: не удалось подключиться, переход в AP");
            /* Если совсем не выходит — возвращаемся в режим настройки. */
            vTaskDelay(pdMS_TO_TICKS(2000));
            wifi_start_ap();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *evt = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "STA: получен IP " IPSTR, IP2STR(&evt->ip_info.ip));
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *e = (wifi_event_ap_staconnected_t *)data;
        ESP_LOGI(TAG, "AP: клиент подключился, AID=%d", e->aid);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *e = (wifi_event_ap_stadisconnected_t *)data;
        ESP_LOGI(TAG, "AP: клиент отключился, AID=%d", e->aid);
    }
}

/* Инициализация WiFi (общая часть). */
static esp_err_t wifi_init_common(void){
    s_wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    return ESP_OK;
}

/* Запуск режима точки доступа (AP) с captive portal. */
static esp_err_t wifi_start_ap(void){
    s_is_ap_mode = true;
    ESP_LOGI(TAG, "Запуск AP '%s'", AP_SSID);

    /* Создаём netif для AP, если ещё не создан. */
    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
    }

    /* Задаём статический IP 192.168.4.1 для AP. */
    esp_netif_ip_info_t ip_info;
    IP4_ADDR(&ip_info.ip,   192, 168, 4, 1);
    IP4_ADDR(&ip_info.gw,   192, 168, 4, 1);
    IP4_ADDR(&ip_info.netmask, 255, 255, 255, 0);
    esp_netif_dhcps_stop(s_ap_netif);
    esp_netif_set_ip_info(s_ap_netif, &ip_info);
    esp_netif_dhcps_start(s_ap_netif);

    wifi_config_t ap_cfg = {
        .ap = {
            .max_connection = AP_MAX_CONN,
            .authmode       = WIFI_AUTH_OPEN,
            .pmf_cfg        = { .required = true },
        },
    };
    strncpy((char *)ap_cfg.ap.ssid, AP_SSID, sizeof(ap_cfg.ap.ssid) - 1);
    ap_cfg.ap.ssid_len = strlen(AP_SSID);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    /* Запускаем DNS-сервер для captive portal. */
    xTaskCreate(dns_server_task, "dns_srv", 4096, NULL, 5, NULL);
    return ESP_OK;
}

/* Запуск режима станции (STA) — подключение к роутеру. */
static esp_err_t wifi_start_sta(void){
    s_is_ap_mode = false;
    ESP_LOGI(TAG, "Запуск STA, SSID='%s'", main_cfg.ssid);

    if (!s_sta_netif) {
        s_sta_netif = esp_netif_create_default_wifi_sta();
    }

    wifi_config_t sta_cfg = { 0 };
    strncpy((char *)sta_cfg.sta.ssid, main_cfg.ssid, sizeof(sta_cfg.sta.ssid) - 1);
    strncpy((char *)sta_cfg.sta.password, main_cfg.psswd, sizeof(sta_cfg.sta.password) - 1);
    sta_cfg.sta.threshold.authmode = (strlen(main_cfg.psswd) == 0)
        ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    return ESP_OK;
}

/* Ожидание подключения в режиме STA. Возвращает true при успехе. */
static bool wifi_wait_for_connect(void){
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE, pdFALSE,
        pdMS_TO_TICKS(WIFI_CONNECT_TIMEOUT_MS));

    if (bits & WIFI_CONNECTED_BIT) {
        return true;
    }
    ESP_LOGW(TAG, "STA: таймаут подключения");
    return false;
}

/* ----------------------- DNS сервер для Captive Portal ----------------------- */

/*
 * Минимальный DNS-сервер: на любой A-запрос отвечает IP 192.168.4.1.
 * Это заставляет телефон/ноутбук открыть браузер и попасть на нашу страницу.
 */
static void dns_server_task(void *arg){
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "DNS: не удалось создать сокет");
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(53),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    bind(sock, (struct sockaddr *)&addr, sizeof(addr));

    uint8_t buf[256];
    ESP_LOGI(TAG, "DNS: captive portal запущен");
    ESP_LOGI(TAG, "Open http://%s/", AP_IP);
    while (1) {
        struct sockaddr_in from;
        socklen_t fromlen = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fromlen);
        if (n < 12) continue;   /* слишком короткий пакет */

        /*
         * Структура DNS-заголовка (12 байт):
         *  [0..1]  ID
         *  [2..3]  Flags
         *  [4..5]  Questions count
         *  [6..7]  Answer RRs
         *  [8..9]  Authority RRs
         *  [10..11] Additional RRs
         *
         * Делаем ответ: копируем ID, ставим QR=1, AA=1, QD=1, AN=1.
         */
        uint16_t id = (buf[0] << 8) | buf[1];
        uint8_t resp[128];
        int r = 0;

        resp[r++] = id >> 8;
        resp[r++] = id & 0xFF;
        resp[r++] = 0x84;   /* QR=1, AA=1 */
        resp[r++] = 0x00;
        resp[r++] = 0x00;   /* QD count */
        resp[r++] = 0x01;
        resp[r++] = 0x00;   /* AN count */
        resp[r++] = 0x01;
        resp[r++] = 0x00;   /* NS count */
        resp[r++] = 0x00;
        resp[r++] = 0x00;   /* AR count */
        resp[r++] = 0x00;

        /* Копируем имя вопроса из запроса (до нулевого байта-терминатора). */
        int q_start = 12;
        int q_len = 0;
        while (q_start + q_len < n && buf[q_start + q_len] != 0) q_len++;
        q_len++;   /* включая терминатор */
        memcpy(resp + r, buf + q_start, q_len);
        r += q_len;

        /* Тип A (1), класс IN (1). */
        resp[r++] = 0x00; resp[r++] = 0x01;
        resp[r++] = 0x00; resp[r++] = 0x01;

        /* Указатель на имя в вопросе (offset 12). */
        resp[r++] = 0xC0; resp[r++] = 0x0C;

        /* Тип A, класс IN, TTL 60, длина данных 4. */
        resp[r++] = 0x00; resp[r++] = 0x01;   /* type A */
        resp[r++] = 0x00; resp[r++] = 0x01;   /* class IN */
        resp[r++] = 0x00; resp[r++] = 0x00;
        resp[r++] = 0x00; resp[r++] = 0x3C;   /* TTL = 60 */
        resp[r++] = 0x00; resp[r++] = 0x04;   /* rdlength = 4 */

        /* IP 192.168.4.1 */
        resp[r++] = 192;
        resp[r++] = 168;
        resp[r++] = 4;
        resp[r++] = 1;

        sendto(sock, resp, r, 0, (struct sockaddr *)&from, fromlen);
    }

    close(sock);
    vTaskDelete(NULL);
}

/* ----------------------- HTTP сервер ----------------------- */


/*
 * Парсер query-строки URI.
 * Ищет ключ 'key' в URI вида "/?a=1&b=2" и кладёт значение в val.
 * URL-decode не делаем — для SSID/пароля это не критично,
 * но базовые символы работают.
 */
static esp_err_t uri_query_get(const char *uri, const char *key, char *val, size_t val_sz){
    const char *q = strchr(uri, '?');
    if (!q) return ESP_ERR_NOT_FOUND;
    q++;   /* пропускаем '?' */

    size_t klen = strlen(key);
    const char *p = q;
    while (*p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            size_t i = 0;
            while (v[i] && v[i] != '&' && i < val_sz - 1) {
                val[i] = v[i];
                i++;
            }
            val[i] = '\0';
            return ESP_OK;
        }
        /* переходим к следующему параметру */
        while (*p && *p != '&') p++;
        if (*p == '&') p++;
    }
    return ESP_ERR_NOT_FOUND;
}


/* URL-decode (простой, для %XX). */
static void url_decode(char *str)
{
    char *src = str, *dst = str;
    while (*src) {
        if (*src == '%' && src[1] && src[2]) {
            char hex[3] = { src[1], src[2], 0 };
            *dst++ = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            *dst++ = ' ';
            src++;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

/**
 * @brief Генерирует главную HTML-страницу
 */
static esp_err_t root_get_handler(httpd_req_t *req) {
	get_wifi_signal_strength();
    char uri[256] = {0};
    httpd_req_get_url_query_str(req, uri, sizeof(uri));
    char tmp[128];

    if (uri_query_get(req->uri, "valdes1", tmp, sizeof(tmp)) == ESP_OK) {
        url_decode(tmp);
        valdes1 = atoi(tmp);
    // Перенаправляем обратно на страницу
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    httpd_resp_send(req, NULL, 0);
        return ESP_OK;
    }
    if (uri_query_get(req->uri, "radio", tmp, sizeof(tmp)) == ESP_OK) {
        url_decode(tmp);
        main_cfg.radio = atoi(tmp);
        nvs_save(NVS_SPACE, "radio", &main_cfg.radio, sizeof(main_cfg.radio));
        set_r();
    // Перенаправляем обратно на страницу
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    httpd_resp_send(req, NULL, 0);
        return ESP_OK;
    }

    /* Обычная отдача страницы. */
//    char response[4096];
	
    char *root_html = malloc(6144);

    if (!root_html) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    int len = snprintf(root_html, 6144,
        "<!DOCTYPE html><html><head><meta http-equiv='Content-Type' content='text/html; charset=UTF-8'><title>Sauna-V6</title><meta name='viewport' content='width=480'><meta name='mobile-web-app-capable' content='yes'><link rel='stylesheet' href='/style.css'></head><body><br><div style='text-align:center'>"
"<div><H1 onclick=\"location.href='/save'\">Сауна V6<br><br>Время - %02d : %02d</H1><H3>RSSI - %d dBm</H3></div>"
"</div><div class='c2'><hr><div class='c'><pre><font size='6'>Темп. в Зале</font> - <font size='6' color='crimson'>%d °C.</font></pre><div><style>a{display:inline-block;padding:1px;background:#fff;border:1px solid #ccc;color:#333;text-decoration:none;margin:2px;}input.switch{-moz-appearance:none;-webkit-appearance:none;-o-appearance:none;appearance:none;margin-top:6px;margin-left:auto;width:60px;height:25px;border-radius:2em;box-shadow:inset -30px 0px 0px 0px white;background-color:#aaa;border:2px outset #aaa;outline:none;-webkit-transition:0.2s;transition:0.2s;}input.switch:checked{box-shadow:inset 30px 0px 0px 0px white;background-color:#73c140;}input{font-size:1.3em}.bt{height:35px;width:95%%;}.h{text-align:center;}</style><div class='h' style='background:#778899'> Сауна . <font color='yellow'>НАГРЕВ : </font><b><font color='%s'> %s</font> . </b></div>"
"<div class='box'><table class='tbl'><tr style='background:#A6EECE'>"
"<th></th><th>Греть</th><th>Вр.Вкл.</th><th>Вр.Выкл.</th></tr>"
"<tr><td><button %s class='bt g_1' onclick='tmSave(\"wkl\",1)'>Включить</button></td><td><select %s class='bt' name='wkl'><option value='1'>2 Ч. 00 М.</option><option value='2' selected>2 Ч. 30 М.</option><option value='3'>3 Ч. 00 М.</option></select></td><td><input disabled size='2' value='%02d:%02d'></td><td><input disabled size='2' value='%02d:%02d'></td></tr>"
"<tr><td><button %s class='bt g_1' onclick='tmSave(\"dop\",1)'>Добавить.</button></td><td><select %s class='bt' name='dop'><option value='20' selected>20 Минут</option><option value='30'>30 М.</option></select></td><td><button %s class='bt g_1' onclick='sts()'>Нагреть ко&nbsp;времени</button></td><td><button name='stop' value='100' class='bt  g_1' onclick='tmSave(\"stop\",1)'>Выключить.</button></td></tr></table></div><div id='s_tm_set' class='box' style='display:none;'> <div>&nbsp;<h2>Задать время готовности.</h2><table class='tbl'><tbody><tr><td>Часы:<br><select class='bt' name='tm'><option value='8'>8</option><option value='9'>9</option><option value='10'>10</option><option value='11'>11</option><option value='12'>12</option><option value='13'>13</option><option value='14'>14</option><option value='15'>15</option><option value='16'>16</option><option value='17'>17</option><option value='18'>18</option><option value='19'>19</option><option selected value='20'>20</option><option value='21'>21</option><option value='22'>22</option></select></td><td>Минуты:<br><select class='bt' name='tm'><option value='0'>00</option><option value='5'>05</option><option value='10'>10</option><option value='15'>15</option><option value='20'>20</option><option value='25'>25</option><option selected value='30'>30</option><option value='35'>35</option><option value='40'>40</option><option value='45'>45</option><option value='50'>50</option><option value='55'>55</option></select></td><td><br><button type='button' class='bt g_1' onclick='tmSave(\"tm\",1)'>Установить</button></td><td><br><button class='bt g_1' onclick='stg()'>&nbsp;&nbsp;Отмена&nbsp;&nbsp;</button></td></tr></tbody></table></div></div><br><div class='h' style='background:#1c87d9'>Режим:<b><font color='yellow'> %s</font></b> .<br>Насос:<b><font color='%s'> %s</font></b></div><div class='box'><table class='tbl'><tr style='background-color:#de8887'><th> День </th><th> Ночь </th><th> Т_День </th><th> Т_Ночь</th></tr><tr><td>c <input disabled size='1' value='%02d'> ч.</td><td>с <input disabled size='1' value='%02d'> ч.</td><td><input disabled size='1' value='%02d'>°C</td><td><input disabled size='1' value='%02d'>°C</td></tr></table><hr><table class='tbl'><tr style='background-color:#de8887'><th>Отключить<br>насос</th><th>Режим<br>по времени</th><th>Режим<br>постоянно</th></tr><tr><td><input %s type='radio' class='switch' name='rj' onclick='rj(1)'></td><td><input %s type='radio' class='switch' name='rj' onclick='rj(2)'></td><td><input %s type='radio' class='switch' name='rj' onclick='rj(3)'></td></tr></table></div><hr><br><br><br>"
"<table class='tbl'><tr><td></td><td></td><td><a href='/sdconf?view=instructions.html' target='_blank'>Инструкция</a></td></tr></table><br><br>"
"<script>function rj(x){(document.createElement('img')).src=(location.href+'?radio='+x);};function tmSave(x,y){var el_name=document.getElementsByName(x);var j=el_name.length;var vald=\"\";var i=0;for(let t_inp of el_name){i++;if(t_inp.value/10<1){vald=vald+'0'+t_inp.value;}else{vald=vald+t_inp.value;}if(i%%j==0){j++;(document.createElement('img')).src=(location.href+'?valdes'+y+'='+vald);console.log((document.createElement('img')).src=(location.href+'?valdes'+y+'='+vald));vald=\"\";}};stg()};function sts(){document.getElementById('s_tm_set').style.display='block';}function stg(){document.getElementById('s_tm_set').style.display='none';}</script></div></div><br></div></body></html>",
time_loc.hour,time_loc.min,rssi,tempSave/10,sauna_wkl_clr,sauna_wkl_txt,bt_wkl,bt_wkl,shour_start,smin_start,shour_stop,smin_stop,bt_dop,bt_dop,bt_ust,term_rj_txt,term_wkl_clr,term_wkl_txt,main_cfg.wremya_d,main_cfg.wremya_n,main_cfg.temp_d/10,main_cfg.temp_n/10,(rj_1 ? "checked" : ""),(rj_2 ? "checked" : ""),(rj_3 ? "checked" : "")
    );
    
    httpd_resp_set_type(req, "text/html");
	httpd_resp_send(req, root_html,len);
	free(root_html);
    return ESP_OK;
}

/* Обработчик save GET  */
static esp_err_t save_get_handler(httpd_req_t *req){
    char uri[256] = {0};
    httpd_req_get_url_query_str(req, uri, sizeof(uri));

    /* Проверяем наличие параметра sv=1 — сохранение настроек. */
    char sv[4] = {0};
    if (uri_query_get(req->uri, "sv", sv, sizeof(sv)) == ESP_OK){
	
        char tmp[128];
/*
        if (uri_query_get(req->uri, "sv", tmp, sizeof(tmp)) == ESP_OK) {
            url_decode(tmp);
          mysave = atoi(tmp);
        }
*/
        mysave = atoi(sv);

		if (mysave == 1) {
        if (uri_query_get(req->uri, "ssid", tmp, sizeof(tmp)) == ESP_OK) {
            url_decode(tmp);
                strncpy(main_cfg.ssid, tmp, sizeof(main_cfg.ssid)-1);
                nvs_save(NVS_SPACE,"ssid", &main_cfg.ssid,sizeof(main_cfg.ssid));
            }
            if (uri_query_get(req->uri, "psswd", tmp, sizeof(tmp)) == ESP_OK) {
                url_decode(tmp);
                strncpy(main_cfg.psswd, tmp, sizeof(main_cfg.psswd)-1);
                nvs_save(NVS_SPACE,"psswd", &main_cfg.psswd,sizeof(main_cfg.psswd));
            }
        }
        if (mysave == 2) {
            if (uri_query_get(req->uri, "loc_hour", tmp, sizeof(tmp)) == ESP_OK) {
                loc_hour = atoi(tmp);
            }
            if (uri_query_get(req->uri, "loc_min", tmp, sizeof(tmp)) == ESP_OK) {
                loc_min = atoi(tmp);
            }
			if (uri_query_get(req->uri, "loc_sec", tmp, sizeof(tmp)) == ESP_OK) {
                loc_sec = atoi(tmp);
            }
    // Установка времени
    struct timeval tv;
    tv.tv_sec = loc_hour * 3600 + loc_min * 60 + loc_sec;
    tv.tv_usec = 0;
    
    // Получаем текущую дату
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);
    
    // Устанавливаем новое время с сохранением даты
    struct tm new_time = timeinfo;
    new_time.tm_hour = loc_hour;
    new_time.tm_min = loc_min;
    new_time.tm_sec = loc_sec;
    
    time_t new_t = mktime(&new_time);
    tv.tv_sec = new_t;
    
    settimeofday(&tv, NULL);
    ESP_LOGI(TAG, "Time set to %02d:%02d:%02d", loc_hour, loc_min, loc_sec);
	ntp_ok = true;
        }
		
        if (mysave == 3) {
            if (uri_query_get(req->uri, "wremya_d", tmp, sizeof(tmp)) == ESP_OK) {
                main_cfg.wremya_d = atoi(tmp);
                nvs_save(NVS_SPACE,"wremya_d", &main_cfg.wremya_d,sizeof(main_cfg.wremya_d));
            }
            if (uri_query_get(req->uri, "wremya_n", tmp, sizeof(tmp)) == ESP_OK) {
                main_cfg.wremya_n = atoi(tmp);
                nvs_save(NVS_SPACE,"wremya_n", &main_cfg.wremya_n,sizeof(main_cfg.wremya_n));
            }
        }
        if (mysave == 4) {
            if (uri_query_get(req->uri, "temp_d", tmp, sizeof(tmp)) == ESP_OK) {
                main_cfg.temp_d = atoi(tmp)*10;
                nvs_save(NVS_SPACE,"temp_d", &main_cfg.temp_d,sizeof(main_cfg.temp_d));
            }
            if (uri_query_get(req->uri, "temp_n", tmp, sizeof(tmp)) == ESP_OK) {
                main_cfg.temp_n = atoi(tmp)*10;
                nvs_save(NVS_SPACE,"temp_n", &main_cfg.temp_n,sizeof(main_cfg.temp_n));
            }
        }
        if (mysave == 5) {
            if (uri_query_get(req->uri, "wremya_s_on", tmp, sizeof(tmp)) == ESP_OK) {
                main_cfg.wremya_s_on = atoi(tmp);
                nvs_save(NVS_SPACE,"wremya_s_on", &main_cfg.wremya_s_on,sizeof(main_cfg.wremya_s_on));
            }
            if (uri_query_get(req->uri, "wremya_s_off", tmp, sizeof(tmp)) == ESP_OK) {
                main_cfg.wremya_s_off = atoi(tmp);
                nvs_save(NVS_SPACE,"wremya_s_off", &main_cfg.wremya_s_off,sizeof(main_cfg.wremya_s_off));
            }
        }
		
		if (mysave == 6) {
            if (uri_query_get(req->uri, "vs_ip", tmp, sizeof(tmp)) == ESP_OK) {
                url_decode(tmp);
                strncpy(main_cfg.vs_ip, tmp, sizeof(main_cfg.vs_ip)-1);
                nvs_save(NVS_SPACE,"vs_ip", &main_cfg.vs_ip,sizeof(main_cfg.vs_ip));
            }
            if (uri_query_get(req->uri, "vs_nm", tmp, sizeof(tmp)) == ESP_OK) {
                url_decode(tmp);
                strncpy(main_cfg.vs_nm, tmp, sizeof(main_cfg.vs_nm)-1);
                nvs_save(NVS_SPACE,"vs_nm", &main_cfg.vs_nm,sizeof(main_cfg.vs_nm));
            }
        }
		
    // Перенаправляем обратно на страницу настроек
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/save");
    httpd_resp_send(req, NULL, 0);
        return ESP_OK;
    }
	
    char *save_html = malloc(6144);
    if (!save_html) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    int len = snprintf(save_html, 6144,
        "<!DOCTYPE html><html><head><meta http-equiv='Content-Type' content='text/html; charset=UTF-8'><title>Настройки</title><meta name='viewport'  content='width=device-width,initial-scale=1'><meta name='mobile-web-app-capable' content='yes'><link rel='stylesheet' href='/style.css'></head><style>.row{margin:6px 0}td{text-align:center}</style><body><div style='text-align: center'><h2>Модуль управления сауной<br><br>и циркуляционным насосом.<br><br>V1 - 20.03.2026</h2></div><div class='c2'><div class='c'><div class='box'><div class='h' style='background:#bdb76d;'>Установки режима работы модуля</div><b>Время - %02d:%02d</b></div><form action='/save' method='GET'><div class='box'><div class='row'><label >Точка доступа:</label><input name='ssid' style='float:right' value='%s'></div><div class='row'><label>Пароль:</label><input name='psswd' style='float:right' value='%s'></div><input type='hidden' name='sv' value='1'><button style='width:110px' class='g_1'>Сохранить</button></div></form><form action='/save' method='GET'><div class='box'><div class='h'>Ручная установка времени в модуле</div><table class='tbl'><tr><th>Часы:</th><th>Минуты:</th><th>Секунды:</th><th style='width:33%%'>Сохранение настроек</th></tr><tr><td><input size='2' name='loc_hour' id='l_h'> ч.</td><td><input size='2' name='loc_min' id='l_m'> м.</td><td><input size='2' name='loc_sec' id='l_s'> с.</td><td><input type='hidden' name='sv' value='2'><button  class='g_1'>Сохранить</button></td></tr></table></div></form><form action='/save' method='GET'><div class='box'><div class='h'>Установка времени работы насоса</div><table class='tbl'><tr><th>Время день:</th><th>Время ночь:</th><th>Сохранение настроек</th></tr><tr><td><input name='wremya_d' type='number' step='1' min='4' max='23' value='%02d'> ч.</td><td><input name='wremya_n' type='number' step='1' min='16' max='23' value='%02d'> ч.</td><td><input type='hidden' name='sv' value='3'><button  class='g_1'>Сохранить</button></td></tr></table></div></form><form action='/save' method='GET'><div class='box'><div class='h'>Установка температуры</div><table class='tbl'><tr><th>Температура день:</th><th>Температура ночь:</th><th>Сохранение настроек</th></tr><tr><td><input name='temp_d' type='number' step='1' min='21' max='26' value='%02d'> °C.</td><td><input name='temp_n' type='number' step='1' min='18' max='26' value='%02d'> °C.</td><td><input type='hidden' name='sv' value='4'><button class='g_1'>Сохранить</button></td></tr></table></div></form><form action='/save' method='GET'><div class='box'><div class='h'>Время работы сауны</div><table class='tbl'><tr><th>Время включения:</th><th>Время выключения:</th><th>Сохранение настроек</th></tr><tr><td><input name='wremya_s_on' type='number' step='1' min='9' max='20' value='%02d'> ч.</td><td><input name='wremya_s_off' type='number' step='1' min='10' max='22' value='%02d'> ч.</td><td><input type='hidden' name='sv' value='5'><button class='g_1'>Сохранить</button></td></tr></table></div></form>"
		"<form action='/save' method='GET'><div class='box'><div class='h'>Настройка опции VSENS</div><div class='row'><label>IP датчика:</label><input name='vs_ip' style='float:right' value='%s'></div><div class='row'><label>Имя датчика:</label><input name='vs_nm' style='float:right' value='%s'></div><input type='hidden' name='sv' value='6'><button style='width:110px' class='g_1'>Сохранить</button></div></form>"
        "<div class='box'><div class='h'>Обновление прошивки</div><table class='tbl'><tr><th>Файл обновления:</th><th style='width:33%%'>Загрузка</th></tr><tr><td style='overflow:hidden'><input type='file' id='firmwareFile' required=''></td><td><button onclick='uploadFirmware()' class='g_1'>Установить</button></td></tr></table></div><br><br><br><table class='tbl'><tr><td><a href='/'>На главную</a></td><td><a href='/sdconf'>SPIFFS_Config</a></td><td><a href='/sdconf?view=instructions.html' target='_blank'>Инструкция</a></td></tr></table><br><br><script>"
        "function updateTime(){const tz = 'Asia/Omsk';const now = new Date();const hourStr= now.toLocaleString('ru-RU',{timeZone:tz,hour:'2-digit'});const minStr = now.toLocaleString('ru-RU',{minute:'2-digit'});const secStr = now.toLocaleString('ru-RU',{second:'2-digit'});document.getElementById('l_h').value = hourStr;document.getElementById('l_m').value = minStr;document.getElementById('l_s').value = secStr;}"
        // обновление 1sec.
        "updateTime();setInterval(updateTime, 1000);"
        "function uploadFirmware(){const fileInput = document.getElementById('firmwareFile');const file = fileInput.files[0];if (file) {fetch('/update', { method: 'POST',body: file, headers: {'Content-Type': 'application/octet-stream'}}).then(response => {if (response.ok) alert('Обновление загружено, устройство перезагружается...'); else alert('Ошибка загрузки!');});};}</script>"
        "</body></div></body></body></html>",
		time_loc.hour,time_loc.min,main_cfg.ssid,main_cfg.psswd,main_cfg.wremya_d,main_cfg.wremya_n,main_cfg.temp_d/10,main_cfg.temp_n/10,main_cfg.wremya_s_on,main_cfg.wremya_s_off,main_cfg.vs_ip,main_cfg.vs_nm
    );

    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, save_html,len);
    free(save_html);
    return ESP_OK;
}

/*
 * Обработчики для captive portal разных ОС.
 * Все они должны либо редиректить на /, либо возвращать специальный ответ.
 */
static esp_err_t redirect_handler(httpd_req_t *req){
    char loc[64];
    snprintf(loc, sizeof(loc), "http://%s/", AP_IP);
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", loc);
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// Встроенные файлы
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[]   asm("_binary_style_css_end");

// Обработчик для style.css
static esp_err_t css_handler(httpd_req_t *req){
    size_t css_size = style_css_end - style_css_start;
    
    httpd_resp_set_type(req, "text/css");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=3600"); // Кеширование на час
    httpd_resp_send(req, (const char *)style_css_start, css_size);
    
    return ESP_OK;
}


//    SPIFFS
static esp_err_t handle_file_upload(httpd_req_t *req);
static void build_file_list(char *buffer, size_t size);
static esp_err_t sdconf_delete_handler(httpd_req_t *req);

static esp_err_t sdconf_handler(httpd_req_t *req) {
    // Проверяем, это запрос на загрузку файла?
    if (strcmp(req->uri, "/sdconf_upload") == 0) {
        return handle_file_upload(req);
    }
    char view_file[64] = {0};
	if (uri_query_get(req->uri, "delete", view_file, sizeof(view_file)) == ESP_OK) {
        return sdconf_delete_handler(req);
    }
    
    // Проверяем, есть ли параметр view
    if (uri_query_get(req->uri, "view", view_file, sizeof(view_file)) == ESP_OK) {
        // Отдаём файл напрямую
        char filepath[128];
        snprintf(filepath, sizeof(filepath), "/spiffs/%s", view_file);
        
        FILE *f = fopen(filepath, "r");
        if (!f) {
            httpd_resp_send_404(req);
            return ESP_FAIL;
        }

        const char *content_type = "text/html";
        if (strstr(view_file, ".css"))     content_type = "text/css";
        else if (strstr(view_file, ".js")) content_type = "application/javascript";
        else if (strstr(view_file, ".txt")) content_type = "text/plain";
        else if (strstr(view_file, ".json")) content_type = "application/json";

        fseek(f, 0, SEEK_END);
        size_t size = ftell(f);
        fseek(f, 0, SEEK_SET);

        char *buf = malloc(size);
        if (!buf) {
            fclose(f);
            httpd_resp_send_500(req);
            return ESP_FAIL;
        }

        fread(buf, 1, size, f);
        fclose(f);

        httpd_resp_set_type(req, content_type);
        httpd_resp_send(req, buf, size);
        free(buf);
        return ESP_OK;
    }

	
    // Основной HTML страницы
    char *html = malloc(4096);
    if (!html) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    // Получаем список файлов
    char file_list[1024] = {0};
    build_file_list(file_list, sizeof(file_list));

    int len = snprintf(html, 4096,
        "<!DOCTYPE html><html><head><meta http-equiv='Content-Type' content='text/html; charset=UTF-8'><title>Config Storage</title><meta name='viewport' content='width=device-width,initial-scale=1.0'><meta name='mobile-web-app-capable' content='yes'><link rel='stylesheet' href='/style.css'></head><style>td,th{border-bottom:1px solid #666}td{height:35px}.row{margin:6px 0}.btn{padding:5px 10px;margin:2px;border:none;border-radius:3px;cursor:pointer;}.btn-red{background:#f44336}</style><div style='text-align: center'><h2>Config Storage</h2></div><body><div class='c2'><div class='c'><div class='box'><div class='h' style='background:#bdb76d;'>Config Storage</div><b>Время - %02d:%02d</b></div><form action='/save' method='GET'><div class='box'><div class='h'>Файлы на диске SPIFFS</div><table><tr><th>Имя файла</th><th>Размер</th><th>Удалить</th></tr>"
        "%s"
        "</table></div></form><div class='upload-form'><h3>Загрузить файл</h3><form method='POST' action='/sdconf_upload' enctype='multipart/form-data'><input type='file' name='file' required=''><br><br><input type='submit' value='&nbsp;&nbsp;Загрузить&nbsp;&nbsp;&nbsp;'></form></div><br><br><br><table class='tbl'><tr><td><a href='/'>На главную</a></td><td></td><td><a href='/sdconf?view=instructions.html' target='_blank'>Инструкция</a></td></tr></table><br><br></body></div></div></html>",
        time_loc.hour,time_loc.min,file_list
    );

    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, html, len);
    free(html);
    return ESP_OK;
}

/* ---------------- Список файлов ---------------- */

static void build_file_list(char *buffer, size_t size) {
    DIR *dir = opendir("/spiffs");
    if (!dir) {
        snprintf(buffer, size, "<tr><td colspan='4'>SPIFFS не смонтирован</td></tr>");
        return;
    }

    struct dirent *entry;
    char *ptr = buffer;
    char *end = buffer + size;
    
    while ((entry = readdir(dir)) != NULL && ptr < end) {
        const char *name = entry->d_name;
        
        // Пропускаем скрытые файлы
        if (name[0] == '.') continue;
		
        char filepath[328];
        snprintf(filepath, sizeof(filepath), "/spiffs/%s", name);
        
        FILE *f = fopen(filepath, "r");
        size_t fsize = 0;
        if (f) {
            fseek(f, 0, SEEK_END);
            fsize = ftell(f);
            fclose(f);
        }
        
        char size_str[16];
        if (fsize < 1024) {
            snprintf(size_str, sizeof(size_str), "%d b", (int)fsize);
        } else {
            snprintf(size_str, sizeof(size_str), "%d kb", (int)(fsize / 1024));
        }
        
        int written = snprintf(ptr, end - ptr,
            "<tr>"
            "<td style='width:100%%'><a href='/sdconf?view=%s' target='_blank'>%s</a></td>"
            "<td class='alr'>%s</td>"
            "<td class='alc'>"
            "<a style='color:white' href='/sdconf?delete=%s' class='btn btn-red' onclick='return confirm(\"Удалить?\")'>X</a>"
            "</td>"
            "</tr>",name,name,size_str,name
        );
        ptr += written;
    }
    
    closedir(dir);
    
    if (ptr == buffer) {
        snprintf(buffer, size, "<tr><td colspan='4'>Файлов нет</td></tr>");
    }
}

/* ---------------- Загрузка файла ---------------- */
static esp_err_t handle_file_upload(httpd_req_t *req) {
    size_t content_len = req->content_len;
    
    // <--- FIX: убран httpd_resp_send_400, заменён на ручной
    if (content_len == 0 || content_len > 50000) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_send(req, NULL, 0);
        return ESP_FAIL;
    }

    char *buf = malloc(content_len + 1);
    if (!buf) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    int ret = httpd_req_recv(req, buf, content_len);
    if (ret <= 0) {
        free(buf);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    // Парсинг multipart/form-data
    char filename[64] = {0};
    char *file_content = NULL;
    size_t file_size = 0;

    char *filename_start = strstr(buf, "filename=\"");
    if (filename_start) {
        filename_start += 10;
        char *filename_end = strchr(filename_start, '"');
        if (filename_end) {
            size_t len = filename_end - filename_start;
            // <--- FIX: ограничиваем длину имени файла, чтобы влезло в filepath
            if (len > 0 && len < sizeof(filename) - 1) {
                strncpy(filename, filename_start, len);
                filename[len] = '\0';
            }
        }
    }

    char *content_start = strstr(buf, "\r\n\r\n");
    if (content_start && strlen(filename) > 0) {
        content_start += 4;
        char *content_end = strstr(content_start, "\r\n--");
        if (!content_end) content_end = strstr(content_start, "\n--");
        
        if (content_end) {
            while (content_end > content_start && 
                   (content_end[-1] == '\r' || content_end[-1] == '\n')) {
                content_end--;
            }
            file_size = content_end - content_start;
            file_content = malloc(file_size);
            if (file_content) {
                memcpy(file_content, content_start, file_size);
            }
        }
    }

    esp_err_t result = ESP_FAIL;
    if (file_content && strlen(filename) > 0) {
        // <--- FIX: увеличен буфер до 128
        char filepath[128];
        snprintf(filepath, sizeof(filepath), "/spiffs/%s", filename);
        
        FILE *f = fopen(filepath, "w");
        if (f) {
            fwrite(file_content, 1, file_size, f);
            fclose(f);
            ESP_LOGI(TAG, "Файл сохранён: %s (%d байт)", filepath, (int)file_size);
            
            httpd_resp_set_status(req, "302 Found");
            httpd_resp_set_hdr(req, "Location", "/sdconf");
            httpd_resp_send(req, NULL, 0);
            result = ESP_OK;
        }
    }

    free(buf);
    if (file_content) free(file_content);
    
    if (result != ESP_OK) {
        httpd_resp_send_500(req);
    }
    return result;
}


/* ---------------- Удаление файла ---------------- */
static esp_err_t sdconf_delete_handler(httpd_req_t *req) {
    char filename[64] = {0};
    if (uri_query_get(req->uri, "delete", filename, sizeof(filename)) == ESP_OK) {
        // <--- FIX: увеличен буфер до 128
        char filepath[128];
        snprintf(filepath, sizeof(filepath), "/spiffs/%s", filename);
        if (unlink(filepath) == 0) {
            ESP_LOGI(TAG, "Файл удалён: %s", filepath);
        } else {
            ESP_LOGE(TAG, "Ошибка удаления файла: %s", filepath);
        }
    }
    
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "/sdconf");
    httpd_resp_send(req, NULL, 0);
    
    return ESP_OK;
}
//  <<< end  NVS

//  start  OTA

static const char *otaTAG = "OTA_UPDATE";
#define OTA_RECV_BUF_LEN 1024

esp_err_t ota_update_post_handler(httpd_req_t *req){
    esp_err_t err;
    esp_ota_handle_t ota_handle = 0;
    const esp_partition_t *update_partition = NULL;
    char *recv_buf = NULL;
    int remaining = req->content_len;
    int recv_len;
    
    ESP_LOGI(otaTAG, "Начало OTA обновления. Размер прошивки: %d байт", remaining);

    if (remaining == 0) {
        ESP_LOGE(otaTAG, "Размер файла равен 0!");
        // Используем httpd_resp_send вместо httpd_resp_send_err
        httpd_resp_send(req,"Empty file", strlen("Empty file"));
        return ESP_FAIL;
    }

    update_partition = esp_ota_get_next_update_partition(NULL);
    if (update_partition == NULL) {
        ESP_LOGE(otaTAG, "Не найден пассивный OTA раздел!");
        httpd_resp_send(req, "No OTA partition", strlen("No OTA partition"));
        return ESP_FAIL;
    }
    ESP_LOGI(otaTAG, "Запись будет вестись в раздел: %s (addr: 0x%x, size: %d)", 
             update_partition->label, update_partition->address, update_partition->size);

    if (req->content_len > update_partition->size) {
        ESP_LOGE(otaTAG, "Прошивка слишком большая для раздела!");
        httpd_resp_send(req,"Firmware too large", strlen("Firmware too large"));
        return ESP_FAIL;
    }

    err = esp_ota_begin(update_partition, OTA_SIZE_UNKNOWN, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(otaTAG, "esp_ota_begin failed, error=%d", err);
        httpd_resp_send(req, "OTA begin failed", strlen("OTA begin failed"));
        return err;
    }

    recv_buf = malloc(OTA_RECV_BUF_LEN);
    if (recv_buf == NULL) {
        ESP_LOGE(otaTAG, "Не хватает памяти для буфера OTA");
        // esp_ota_abort нет в старой версии, просто выходим, не вызывая esp_ota_end
        httpd_resp_send(req, "Out of memory", strlen("Out of memory"));
        return ESP_ERR_NO_MEM;
    }

    while (remaining > 0) {
        int to_read = (remaining > OTA_RECV_BUF_LEN) ? OTA_RECV_BUF_LEN : remaining;
        
        recv_len = httpd_req_recv(req, recv_buf, to_read);
        
        if (recv_len <= 0) {
            if (recv_len == HTTPD_SOCK_ERR_TIMEOUT) {
                ESP_LOGW(otaTAG, "Таймаут сокета при приеме OTA");
                continue; 
            }
            ESP_LOGE(otaTAG, "Ошибка приема данных: %d", recv_len);
            err = ESP_FAIL;
            goto exit_ota;
        }

        err = esp_ota_write(ota_handle, (const void *)recv_buf, recv_len);
        if (err != ESP_OK) {
            ESP_LOGE(otaTAG, "Ошибка записи во флеш: %d", err);
            goto exit_ota;
        }

        remaining -= recv_len;

        // Даем время другим задачам
        vTaskDelay(10 / portTICK_PERIOD_MS);
    }

    ESP_LOGI(otaTAG, "Прием данных завершен. Проверка образа...");

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        if (err == ESP_ERR_OTA_VALIDATE_FAILED) {
            ESP_LOGE(otaTAG, "Образ прошивки не прошел проверку!");
        } else {
            ESP_LOGE(otaTAG, "esp_ota_end failed! Error: %d", err);
        }
        goto exit_ota;
    }

    err = esp_ota_set_boot_partition(update_partition);
    if (err != ESP_OK) {
        ESP_LOGE(otaTAG, "esp_ota_set_boot_partition failed! Error: %d", err);
        goto exit_ota;
    }

    ESP_LOGI(otaTAG, "OTA обновление успешно завершено! Перезагрузка через 1 сек...");
    
    // Используем httpd_resp_send вместо httpd_resp_sendstr
    const char *resp_str = "Update success, rebooting...";
    httpd_resp_send(req, resp_str, strlen(resp_str));
    
    vTaskDelay(pdMS_TO_TICKS(2000));
    esp_restart();
    return ESP_OK;

exit_ota:
    // esp_ota_abort нет, просто освобождаем память и отправляем ошибку
    if (recv_buf) {
        free(recv_buf);
    }
    
    httpd_resp_send(req, "OTA update failed", strlen("OTA update failed"));
    return err;
}



//  << end  OTA

//  server
static esp_err_t httpd_start_server(void){
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
	config.stack_size = 16384;  // 16 КБ вместо 4 КБ
    config.lru_purge_enable = true;
    config.uri_match_fn     = httpd_uri_match_wildcard;

    if (httpd_start(&server_httpd, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Ошибка запуска HTTPD");
        return ESP_FAIL;
    }

    /* Главная страница. */
    httpd_uri_t root_uri = {
        .uri       = "/",
        .method    = HTTP_GET,
        .handler   = root_get_handler,
		.user_ctx = NULL
    };
    httpd_register_uri_handler(server_httpd, &root_uri);
	
	// style.css
	httpd_uri_t css_uri = {
            .uri       = "/style.css",
            .method    = HTTP_GET,
            .handler   = css_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server_httpd, &css_uri);
	
	    // save страница.
    httpd_uri_t save_uri = {
        .uri       = "/save",
        .method    = HTTP_GET,
        .handler   = save_get_handler,
		.user_ctx = NULL
    };
    httpd_register_uri_handler(server_httpd, &save_uri);

    // Страница управления SPIFFS
    httpd_uri_t sdconf_uri = {
        .uri       = "/sdconf",
        .method    = HTTP_GET,
        .handler   = sdconf_handler,
        .user_ctx  = NULL
    };
    httpd_register_uri_handler(server_httpd, &sdconf_uri);

    // Загрузка файла
    httpd_uri_t upload_uri = {
        .uri       = "/sdconf_upload",
        .method    = HTTP_POST,
        .handler   = handle_file_upload,
        .user_ctx  = NULL
    };
    httpd_register_uri_handler(server_httpd, &upload_uri);

    // Удаление файла
    httpd_uri_t delete_uri = {
        .uri       = "/sdconf",
        .method    = HTTP_GET,
        .handler   = sdconf_delete_handler,
        .user_ctx  = NULL
    };
    httpd_register_uri_handler(server_httpd, &delete_uri);
	
    // Регистрируем обработчик для страницы обновления
    httpd_uri_t uri_update = {
        .uri       = "/update",
        .method    = HTTP_POST,
        .handler   = ota_update_post_handler,
        .user_ctx  = NULL
    };
    httpd_register_uri_handler(server_httpd, &uri_update);

    if (s_is_ap_mode) {
        const char *cp_uris[] = {
            "/generate_204",            /* Android */
            "/hotspot-detect.html",     /* Apple */
            "/connectivity-check.html", /* Firefox */
            "/ncsi.txt",                /* Windows */
            "/redirect",                /* Microsoft */
            "/fwlink",
            NULL
        };
        for (int i = 0; cp_uris[i]; i++) {
            httpd_uri_t u = {
                .uri     = cp_uris[i],
                .method  = HTTP_GET,
                .handler = redirect_handler,
            };
            httpd_register_uri_handler(server_httpd, &u);
        }
    }

    ESP_LOGI(TAG, "HTTP-сервер запущен");
    return ESP_OK;
}

/* ----------------------- NTP ----------------------- */

/* Callback: вызывается при успешной синхронизации времени. */
static void time_sync_cb(struct timeval *tv){
    ESP_LOGI(TAG, "NTP: время синхронизировано");
    s_time_synced = true;

    /* После первой синхронизации ставим интервал раз в час. */
    sntp_set_sync_interval(3600 * 1000 * 24);

    /* Локальное время для проверки. */
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char buf[32];
    strftime(buf, sizeof(buf), "%d.%m.%Y %H:%M:%S", &tm);
    ESP_LOGI(TAG, "Текущее время: %s", buf);
}

/* Инициализация SNTP-клиента. */
static void ntp_init(void){
    ESP_LOGI(TAG, "Запуск NTP");
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
//    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);  //qwen
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "ru.pool.ntp.org");
	esp_sntp_setservername(2, "ntp1.vniiftri.ru");
	setenv("TZ", "OMST-6", 1);
    tzset();
    sntp_set_time_sync_notification_cb(time_sync_cb);
    /* Первоначальный интервал — 20 секунд (до первой синхронизации). */
    esp_sntp_set_sync_interval(20000);
    esp_sntp_init();
}

//  spiffs
   static esp_err_t init_spiffs(void) {
   
       esp_vfs_spiffs_conf_t conf = {
           .base_path = "/spiffs",
           .partition_label = NULL, // Монтируем первый найденный spiffs раздел
           .max_files = 5,          // Максимум открытых файлов
           .format_if_mount_failed = true // Форматировать, если не удалось смонтировать
       };

       esp_err_t ret = esp_vfs_spiffs_register(&conf);
       if (ret != ESP_OK) {
           ESP_LOGE(TAG, "Ошибка монтирования SPIFFS: %s", esp_err_to_name(ret));
           return ret;
       }

       size_t total = 0, used = 0;
       ret = esp_spiffs_info(NULL, &total, &used);
       if (ret != ESP_OK) {
           ESP_LOGE(TAG, "Ошибка получения информации о SPIFFS");
       } else {
           ESP_LOGI(TAG, "SPIFFS: всего %d байт, занято %d байт", total, used);
       }
       return ret;
   }
//  rssi
void get_wifi_signal_strength(){
    wifi_ap_record_t ap_info;
    
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
         rssi = ap_info.rssi;
        ESP_LOGI("WiFi", "Уровень сигнала: %d dBm", rssi);
    } else {
        ESP_LOGE("WiFi", "Не удалось получить информацию о AP");
    }
}

// parser V_SENS

/**
 * @brief Тип функции-коллбэка для обработки каждой пары ключ:значение
 * 
 * @param key Указатель на ключ (НЕ нуль-терминированный!)
 * @param key_len Длина ключа
 * @param value Указатель на значение (НЕ нуль-терминированное!)
 * @param val_len Длина значения
 * @param user_data Произвольные данные, переданные в парсер
 */
typedef void (*kv_callback_t)(const char* key,size_t key_len,const char* value,size_t val_len);

/**
 * @brief Универсальный парсер пар ключ:значение с коллбэком
 */
int parse_kv_string(const char* input_str, kv_callback_t callback){
    if (!input_str || !callback) return 0;

    int pairs_found = 0;
    const char* ptr = input_str;

    while (*ptr != '\0') {
        // Ищем ':'
        const char* colon = strchr(ptr, ':');
        if (!colon) {
            // Двоеточия нет — пропускаем до следующей ';' (защита от мусора)
            const char* next = strchr(ptr, ';');
            if (!next) break;
            ptr = next + 1;
            continue;
        }

        // Ищем ';'
        const char* semicolon = strchr(colon + 1, ';');
        if (!semicolon) semicolon = ptr + strlen(ptr);

        size_t key_len = colon - ptr;
        size_t val_len = semicolon - (colon + 1);
        const char* val_ptr = colon + 1;

        // Вызываем коллбэк с найденной парой
        callback(ptr, key_len, val_ptr, val_len);
        pairs_found++;

        ptr = semicolon + 1;
    }

    return pairs_found;
}

// Коллбэк — вызывается для каждой пары
void sensor_callback(const char* key, size_t key_len,const char* value, size_t val_len){
    // Вспомогательное сравнение
    #define KEY_IS(name) (key_len == strlen(name) && strncmp(key, name, key_len) == 0)
        // Неизвестный ключ — просто считаем
        ESP_LOGW("CB", "Неизвестный ключ: %.*s = %.*s",(int)key_len, key, (int)val_len, value);
    
    #undef KEY_IS
}


// 1. Функция HTTP-запроса
#include "esp_http_client.h"

static const char* vsTAG = "V_SENS";
const char* V_SENS_IP = "192.168.1.224";
// Размер буфера под ответ. Наша строка ~80 байт, берём с запасом.
#define HTTP_BUFFER_SIZE 256
// #define V_SENS_IP "192.168.1.224"
/**
 * @brief Делает GET-запрос на http://<V_SENS_IP>/sensors и кладёт ответ в буфер
 * 
 * @param V_SENS_IP IP-адрес сервера (например, "192.168.1.100")
 * @param out_buffer Буфер, куда будет записан ответ
 * @param buffer_size Размер буфера
 * @return ESP_OK при успехе, иначе код ошибки
 */
esp_err_t get_v_ses_data(const char* V_SENS_IP, char* out_buffer, size_t buffer_size) {
    if (!V_SENS_IP || !out_buffer || buffer_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    // Формируем URL
    char url[64];
    snprintf(url, sizeof(url), "http://%s/sensors", V_SENS_IP);
    ESP_LOGI(vsTAG, "Запрос: %s", url);

    // Конфигурация HTTP-клиента
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 3000,          // Таймаут 3 секунды — ВАЖНО!
        .disable_auto_redirect = false,
        .buffer_size = 512,          // Внутренний буфер чтения
    };

    // Инициализируем клиент (выделяется немного памяти в куче)
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        ESP_LOGE(vsTAG, "Не удалось создать HTTP-клиент");
        return ESP_FAIL;
    }

    // Выполняем запрос (блокирующий вызов, но с таймаутом)
    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK) {
        ESP_LOGE(vsTAG, "HTTP-запрос завершился ошибкой: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return err;
    }

    // Проверяем HTTP-статус (должен быть 200 OK)
    int status_code = esp_http_client_get_status_code(client);
    if (status_code != 200) {
        ESP_LOGE(vsTAG, "Сервер вернул HTTP %d (ожидался 200)", status_code);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    // Проверяем размер ответа, чтобы не переполнить буфер
    int content_length = esp_http_client_get_content_length(client);
    ESP_LOGI(vsTAG, "Длина ответа: %d байт", content_length);
    
    if (content_length < 0 || content_length >= (int)buffer_size) {
        ESP_LOGE(vsTAG, "Ответ слишком большой или невалидный: %d", content_length);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    // Читаем тело ответа в наш буфер
    int read_len = esp_http_client_read(client, out_buffer, buffer_size - 1);
    if (read_len <= 0) {
        ESP_LOGE(vsTAG, "Не удалось прочитать тело ответа");
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }
    
    // Гарантируем терминацию строки (наш парсер её ожидает)
    out_buffer[read_len] = '\0';
    ESP_LOGI(vsTAG, "Получено: %s", out_buffer);

    // Освобождаем ресурсы клиента
    esp_http_client_cleanup(client);
    return ESP_OK;
}


   
/* ---------------- Точка входа ---------------- */
void app_main(void){
	    ESP_LOGI(TAG, "=== Start APP ===");
    /* 1. Инициализация NVS и загрузка настроек. */
    ESP_ERROR_CHECK(nvs_init_storage());
		load_conf();
    // Запускаем таймер, который проверяет Каждую секунду
    esp_timer_handle_t sec_timer;
    esp_timer_create_args_t args = {
        .callback = second_timer_callback,
        .name = "second_timer"
    };
    esp_timer_create(&args, &sec_timer);
    esp_timer_start_periodic(sec_timer, 1000000);  // Каждую секунду
	
	//  timer for button
	esp_timer_handle_t button_timer;
	esp_timer_create_args_t args2 = {
        .callback = button_timer_callback,
        .name = "button_timer"
    };
    esp_timer_create(&args2, &button_timer);
    esp_timer_start_periodic(button_timer, 10000);

	ESP_ERROR_CHECK(init_spiffs());
    /* 2. Общая инициализация WiFi. */
    wifi_init_common();
    /* 3. Выбор режима работы. */
    if (!flag_conf) {
        // Нет настроек — запускаем AP с captive portal. 
        ESP_LOGI(TAG, "Set mode (AP)");
        wifi_start_ap();
    } else {
        // Есть настройки — подключаемся к роутеру. 
        ESP_LOGI(TAG, "Work mode (STA)");
        wifi_start_sta();
        if (wifi_wait_for_connect()) {
            ntp_init();
			
    ESP_LOGI(vsTAG, "=== Запуск клиента датчиков ===");
    // ВАЖНО: к этому моменту ESP32 уже должен быть подключён к Wi-Fi!
    char response_buffer[HTTP_BUFFER_SIZE];
    // 1. Получаем данные по HTTP
    if (get_v_ses_data(V_SENS_IP, response_buffer, sizeof(response_buffer)) == ESP_OK) {
        // 2. Парсим строку (функция из прошлого ответа)
		int count = parse_kv_string(response_buffer, sensor_callback);
        if (count) {
            ESP_LOGI(vsTAG, "--- Данные с V_SENS ---");
            ESP_LOGI(vsTAG, "==== %s",response_buffer);
        } else {
            ESP_LOGW(vsTAG, "Ответ получен, но парсинг не удался");
        }
    } else {
        ESP_LOGE(vsTAG, "Не удалось получить данные с сервера");
    }
			
        } else {
            // Не удалось — fallback в AP. 
            ESP_LOGW(TAG, "Noconnect, return AP");
            wifi_start_ap();
        }
    }

    /* 4. HTTP-сервер (всегда). */
    httpd_start_server();
    init_gpio();
    xTaskCreate(sauna_task, "sauna_task", 4096, NULL, 5, NULL);

    ESP_LOGI(TAG, "=== Запустились. Работаем.... ===");
}