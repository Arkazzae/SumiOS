/* Answers of the three services from 22 December 2026, as they came. */
#pragma once

static const char forecast_gdansk[] =
    "{\"latitude\":54.355087,\"longitude\":18.63427,\"generationtime_ms\":0.6705522537231445,\"u"
    "tc_offset_seconds\":3600,\"timezone\":\"Europe/Warsaw\",\"timezone_abbreviation\":\"GMT+1\",\""
    "elevation\":9.0,\"hourly_units\":{\"time\":\"unixtime\",\"temperature_2m\":\"°C\",\"apparent_tem"
    "perature\":\"°C\",\"precipitation_probability\":\"%\",\"weather_code\":\"wmo code\",\"wind_speed"
    "_10m\":\"km/h\"},\"hourly\":{\"time\":[1797908400,1797912000,1797915600,1797919200,17979228"
    "00,1797926400,1797930000,1797933600,1797937200,1797940800,1797944400,1797948000,1797"
    "951600,1797955200,1797958800,1797962400,1797966000,1797969600,1797973200,1797976800,"
    "1797980400,1797984000,1797987600,1797991200,1797994800,1797998400,1798002000,1798005"
    "600,1798009200,1798012800,1798016400,1798020000,1798023600,1798027200,1798030800,179"
    "8034400,1798038000,1798041600,1798045200,1798048800,1798052400,1798056000,1798059600"
    ",1798063200,1798066800,1798070400,1798074000,1798077600],\"temperature_2m\":[5.1,4.6,4"
    ".0,3.3,3.0,3.3,4.0,4.9,5.5,5.8,5.8,5.7,5.5,5.5,5.5,5.6,5.8,5.8,5.9,5.9,5.9,5.8,5.6,5"
    ".6,5.6,5.5,5.3,5.2,4.5,4.3,4.2,4.8,5.1,5.2,5.5,5.6,5.3,5.2,4.8,4.6,4.0,3.2,2.9,3.1,3"
    ".4,3.7,3.9,3.9],\"apparent_temperature\":[3.0,2.8,2.1,1.0,0.8,1.2,2.0,2.7,3.2,3.6,3.5,"
    "3.4,3.3,3.4,3.3,3.4,3.5,3.5,3.4,3.3,3.1,3.0,2.8,2.9,2.8,2.6,2.5,2.3,1.5,1.3,1.1,1.8,"
    "2.2,2.6,3.4,3.8,3.5,3.0,2.4,2.0,1.1,0.4,0.0,0.3,0.7,1.1,1.2,1.1],\"precipitation_prob"
    "ability\":[0,5,3,0,3,5,5,3,0,0,0,0,0,3,3,0,0,5,10,8,8,13,13,15,18,15,13,10,8,5,5,3,3,"
    "0,0,3,3,3,0,8,9,10,10,9,7,5,3,1],\"weather_code\":[3,3,2,45,3,3,3,3,3,3,3,3,3,3,3,3,3,"
    "3,3,3,3,3,3,3,3,3,2,3,3,1,2,1,2,2,2,3,3,3,3,3,2,2,3,3,3,3,3,3],\"wind_speed_10m\":[4.3"
    ",1.5,2.6,4.0,2.9,2.5,3.1,4.5,5.6,5.8,6.5,6.8,6.5,6.1,7.6,7.6,7.9,8.0,9.0,9.8,10.3,10"
    ".0,10.5,10.2,10.5,9.8,8.8,9.4,9.6,8.8,9.7,8.4,7.8,6.4,3.7,1.5,2.5,4.0,5.4,5.9,6.9,5."
    "8,6.1,6.9,7.0,6.3,6.9,7.3]},\"daily_units\":{\"time\":\"unixtime\",\"weather_code\":\"wmo cod"
    "e\",\"temperature_2m_max\":\"°C\",\"temperature_2m_min\":\"°C\",\"precipitation_probability_ma"
    "x\":\"%\",\"wind_speed_10m_max\":\"km/h\",\"sunrise\":\"unixtime\",\"sunset\":\"unixtime\"},\"daily\""
    ":{\"time\":[1797894000,1797980400,1798066800,1798153200,1798239600,1798326000,17984124"
    "00],\"weather_code\":[61,3,51,61,3,61,61],\"temperature_2m_max\":[5.9,5.9,4.5,8.0,11.4,1"
    "0.8,6.9],\"temperature_2m_min\":[3.0,2.9,3.4,4.2,8.0,3.6,3.9],\"precipitation_probabili"
    "ty_max\":[10,18,8,18,34,48,29],\"wind_speed_10m_max\":[9.8,10.5,9.4,12.6,17.2,15.3,21.5"
    "],\"sunrise\":[1797923096,1798009524,1798095947,1798182366,1798268781,1798355191,17984"
    "41597],\"sunset\":[1797949390,1798035823,1798122261,1798208701,1798295145,1798381592,1"
    "798468042]}}";

static const char forecast_new_york[] =
    "{\"latitude\":40.710335,\"longitude\":-73.99308,\"generationtime_ms\":0.5513429641723633,\""
    "utc_offset_seconds\":-18000,\"timezone\":\"America/New_York\",\"timezone_abbreviation\":\"GM"
    "T-5\",\"elevation\":32.0,\"hourly_units\":{\"time\":\"unixtime\",\"temperature_2m\":\"°C\",\"appar"
    "ent_temperature\":\"°C\",\"precipitation_probability\":\"%\",\"weather_code\":\"wmo code\",\"win"
    "d_speed_10m\":\"km/h\"},\"hourly\":{\"time\":[1797908400,1797912000,1797915600,1797919200,1"
    "797922800,1797926400,1797930000,1797933600,1797937200,1797940800,1797944400,17979480"
    "00,1797951600,1797955200,1797958800,1797962400,1797966000,1797969600,1797973200,1797"
    "976800,1797980400,1797984000,1797987600,1797991200,1797994800,1797998400,1798002000,"
    "1798005600,1798009200,1798012800,1798016400,1798020000,1798023600,1798027200,1798030"
    "800,1798034400,1798038000,1798041600,1798045200,1798048800,1798052400,1798056000,179"
    "8059600,1798063200,1798066800,1798070400,1798074000,1798077600],\"temperature_2m\":[4."
    "8,4.0,2.9,2.0,1.3,0.8,0.2,-0.2,-0.3,-0.4,-0.0,2.3,4.1,5.5,6.5,7.2,7.6,7.5,6.0,3.8,2."
    "8,2.2,1.7,1.1,0.7,0.4,0.2,0.1,-0.0,-0.0,0.1,1.1,2.8,5.0,5.5,7.3,11.4,11.4,13.1,13.3,"
    "13.2,13.4,13.0,12.7,12.4,12.4,12.2,12.5],\"apparent_temperature\":[-0.4,-1.4,-1.9,-2.3"
    ",-3.0,-3.4,-4.0,-4.3,-4.1,-4.0,-3.3,-1.2,0.6,2.6,3.6,4.5,4.8,4.2,2.3,0.4,-0.6,-1.2,-"
    "1.6,-2.1,-2.5,-2.9,-3.3,-3.2,-3.3,-3.2,-3.3,-2.0,-0.0,1.8,2.9,4.6,8.2,8.0,9.2,9.4,9."
    "3,9.7,9.6,8.9,8.7,8.4,8.1,7.8],\"precipitation_probability\":[0,0,0,0,0,0,0,0,0,0,0,1,"
    "1,1,1,1,1,1,1,1,1,0,0,0,0,0,0,1,1,1,1,1,1,1,4,4,13,13,13,13,11,11,11,11,11,11,51,51]"
    ",\"weather_code\":[0,0,0,0,0,0,0,0,0,0,2,1,0,0,0,0,1,1,2,0,0,0,1,0,0,0,0,0,2,3,3,3,3,3"
    ",3,3,3,3,3,3,3,3,3,53,3,3,3,3],\"wind_speed_10m\":[12.7,14.5,11.3,8.7,9.0,9.4,9.8,9.3,"
    "7.6,7.2,4.8,7.6,8.4,5.2,4.5,2.9,3.6,6.1,9.2,7.2,7.7,7.4,6.9,6.5,6.2,6.3,7.4,6.1,6.6,"
    "5.8,7.1,5.9,5.4,10.1,7.1,10.5,20.4,21.4,27.0,27.2,27.0,26.3,23.9,26.2,26.1,27.6,28.0"
    ",33.5]},\"daily_units\":{\"time\":\"unixtime\",\"weather_code\":\"wmo code\",\"temperature_2m_m"
    "ax\":\"°C\",\"temperature_2m_min\":\"°C\",\"precipitation_probability_max\":\"%\",\"wind_speed_1"
    "0m_max\":\"km/h\",\"sunrise\":\"unixtime\",\"sunset\":\"unixtime\"},\"daily\":{\"time\":[1797829200"
    ",1797915600,1798002000,1798088400,1798174800,1798261200,1798347600],\"weather_code\":["
    "3,2,53,82,73,3,3],\"temperature_2m_max\":[12.3,7.7,13.4,14.5,9.9,9.2,8.8],\"temperature"
    "_2m_min\":[2.9,-0.4,-0.0,9.9,2.3,2.3,5.6],\"precipitation_probability_max\":[6,1,51,100"
    ",88,1,21],\"wind_speed_10m_max\":[29.9,11.3,37.1,54.3,35.5,27.7,18.6],\"sunrise\":[17978"
    "55390,1797941820,1798028249,1798114674,1798201097,1798287518,1798373936],\"sunset\":[1"
    "797888711,1797975142,1798061575,1798148009,1798234445,1798320882,1798407320]}}";

static const char air_gdansk[] =
    "{\"latitude\":54.4,\"longitude\":18.600002,\"generationtime_ms\":0.4048347473144531,\"utc_o"
    "ffset_seconds\":3600,\"timezone\":\"Europe/Warsaw\",\"timezone_abbreviation\":\"GMT+1\",\"elev"
    "ation\":9.0,\"current_units\":{\"time\":\"unixtime\",\"interval\":\"seconds\",\"european_aqi\":\"E"
    "AQI\",\"pm2_5\":\"μg/m³\",\"pm10\":\"μg/m³\",\"nitrogen_dioxide\":\"μg/m³\",\"ozone\":\"μg/m³\",\"alde"
    "r_pollen\":\"grains/m³\",\"birch_pollen\":\"grains/m³\",\"grass_pollen\":\"grains/m³\",\"mugwort"
    "_pollen\":\"grains/m³\",\"ragweed_pollen\":\"grains/m³\",\"olive_pollen\":\"grains/m³\"},\"curre"
    "nt\":{\"time\":1797908400,\"interval\":3600,\"european_aqi\":46,\"pm2_5\":25.0,\"pm10\":32.6,\"n"
    "itrogen_dioxide\":13.3,\"ozone\":18.0,\"alder_pollen\":0.0,\"birch_pollen\":0.0,\"grass_poll"
    "en\":0.0,\"mugwort_pollen\":0.0,\"ragweed_pollen\":0.0,\"olive_pollen\":0.0}}";

static const char air_new_york[] =
    "{\"latitude\":40.699997,\"longitude\":-74.0,\"generationtime_ms\":0.15878677368164062,\"utc"
    "_offset_seconds\":-18000,\"timezone\":\"America/New_York\",\"timezone_abbreviation\":\"GMT-5"
    "\",\"elevation\":32.0,\"current_units\":{\"time\":\"unixtime\",\"interval\":\"seconds\",\"european"
    "_aqi\":\"EAQI\",\"pm2_5\":\"μg/m³\",\"pm10\":\"μg/m³\",\"nitrogen_dioxide\":\"μg/m³\",\"ozone\":\"μg/m"
    "³\",\"alder_pollen\":\"grains/m³\",\"birch_pollen\":\"grains/m³\",\"grass_pollen\":\"grains/m³\","
    "\"mugwort_pollen\":\"grains/m³\",\"ragweed_pollen\":\"grains/m³\",\"olive_pollen\":\"grains/m³\""
    "},\"current\":{\"time\":1797908400,\"interval\":3600,\"european_aqi\":61,\"pm2_5\":11.1,\"pm10\""
    ":13.3,\"nitrogen_dioxide\":62.4,\"ozone\":6.0,\"alder_pollen\":null,\"birch_pollen\":null,\"g"
    "rass_pollen\":null,\"mugwort_pollen\":null,\"ragweed_pollen\":null,\"olive_pollen\":null}}";

static const char search_berlin[] =
    "{\"results\":[{\"id\":2950159,\"name\":\"Berlin\",\"latitude\":52.52437,\"longitude\":13.41053,\""
    "elevation\":74.0,\"feature_code\":\"PPLC\",\"country_code\":\"DE\",\"admin1_id\":2950157,\"admin"
    "3_id\":6547383,\"admin4_id\":6547539,\"timezone\":\"Europe/Berlin\",\"population\":3426354,\"p"
    "ostcodes\":[\"10967\",\"13347\"],\"country_id\":2921044,\"country\":\"Niemcy\",\"admin1\":\"Land B"
    "erlin\",\"admin3\":\"Berlin, Stadt\",\"admin4\":\"Berlin\"},{\"id\":5083330,\"name\":\"Berlin\",\"la"
    "titude\":44.46867,\"longitude\":-71.18508,\"elevation\":311.0,\"feature_code\":\"PPL\",\"count"
    "ry_code\":\"US\",\"admin1_id\":5090174,\"admin2_id\":5084973,\"admin3_id\":5083340,\"timezone\""
    ":\"America/New_York\",\"population\":9367,\"postcodes\":[\"03570\"],\"country_id\":6252001,\"co"
    "untry\":\"Stany Zjednoczone\",\"admin1\":\"New Hampshire\",\"admin2\":\"Hrabstwo Coös\",\"admin3"
    "\":\"City of Berlin\"},{\"id\":4500771,\"name\":\"Berlin\",\"latitude\":39.79123,\"longitude\":-7"
    "4.92905,\"elevation\":50.0,\"feature_code\":\"PPL\",\"country_code\":\"US\",\"admin1_id\":510176"
    "0,\"admin2_id\":4501019,\"admin3_id\":4500776,\"timezone\":\"America/New_York\",\"population\""
    ":7590,\"postcodes\":[\"08009\"],\"country_id\":6252001,\"country\":\"Stany Zjednoczone\",\"admi"
    "n1\":\"New Jersey\",\"admin2\":\"Hrabstwo Camden\",\"admin3\":\"Borough of Berlin\"},{\"id\":5245"
    "497,\"name\":\"Berlin\",\"latitude\":43.96804,\"longitude\":-88.94345,\"elevation\":246.0,\"fea"
    "ture_code\":\"PPL\",\"country_code\":\"US\",\"admin1_id\":5279468,\"admin2_id\":5255015,\"admin3"
    "_id\":5245510,\"timezone\":\"America/Chicago\",\"population\":5420,\"postcodes\":[\"54923\"],\"c"
    "ountry_id\":6252001,\"country\":\"Stany Zjednoczone\",\"admin1\":\"Wisconsin\",\"admin2\":\"Hrab"
    "stwo Green Lake\",\"admin3\":\"City of Berlin\"}],\"generationtime_ms\":0.202196}";

static const char search_none[] =
    "{\"generationtime_ms\":0.055386}";

static const char service_error[] =
    "{\"error\":true,\"reason\":\"Latitude must be in range of -90 to 90°. Given: 500.0.\"}";
