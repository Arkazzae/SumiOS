#include "units.h"

enum { LENGTH, MASS, VOLUME = 3, SPEED, AREA, DATA, TIME, ENERGY, POWER, PRESSURE, ANGLE };

/* Exact by definition: the international yard and pound of 1959, the US gallon of 231 cubic
 * inches, standard gravity, the standard atmosphere and the thermochemical calorie. */
#define INCH    0.0254
#define MILE    (5280 * 12 * INCH)
#define POUND   0.45359237
#define GALLON  (231 * INCH * INCH * INCH * 1000)
#define GRAVITY 9.80665
#define PI      3.14159265358979323846

#define SYMBOL(size, names, ru, kind, group)           {size, 0, names, ru, NULL, 0, kind, group}
#define WORD(size, names, ru, name, part, kind, group) {size, 0, names, ru, name, part, kind, group}

const unit_t UNITS[] = {
    WORD(1852, "nmi NM mille milles seemeile seemeilen", "нми", text_nautical_mile, TEXT_NAUTICAL_MILE_PART, LENGTH,
         OTHER),
    SYMBOL(1000,
           "km kilometr kilometra kilometry kilometrów kilometre kilometres kilometer kilometers "
           "kilometro kilometros",
           "км километр километра километры километров", LENGTH, METRIC),
    WORD(MILE, "mi mile miles mila mil milę mili milla millas meile meilen",
         "мили миля милю миль", text_mile, TEXT_MILE_PART, LENGTH, US),
    SYMBOL(1, "m metr metra metry metrów metre metres meter meters metro metros",
           "м метр метра метры метров", LENGTH, METRIC),
    WORD(36 * INCH, "yd yard yards jard jarda jardy jardów yarda yardas",
         "ярды ярд ярда ярдов", text_yard, TEXT_YARD_PART, LENGTH, US | RARE),
    WORD(12 * INCH, "ft foot feet stopa stopy stóp stopę pied pieds pie pies fuß fuss füße fuesse",
         "футы фут фута футов", text_foot, TEXT_FOOT_PART, LENGTH, US),
    WORD(INCH, "in inch inches cale cali cala calu pouce pouces pulgada pulgadas zoll",
         "дюймы дюйм дюйма дюймов", text_inch, TEXT_INCH_PART, LENGTH, US),
    SYMBOL(0.01,
           "cm centymetr centymetra centymetry centymetrów centimetre centimetres "
           "centimeter centimeters centimetro centimetros",
           "см сантиметр сантиметра сантиметры сантиметров", LENGTH, METRIC),
    SYMBOL(0.001,
           "mm milimetr milimetra milimetry milimetrów millimetre millimetres millimeter "
           "millimeters milimetro milimetros",
           "мм миллиметр миллиметра миллиметры миллиметров", LENGTH, METRIC),

    SYMBOL(1000, "t tona tony ton tonę tonne tonnes tons tonelada toneladas tonnen",
           "т тонна тонну тонны тонн", MASS, METRIC),
    SYMBOL(1, "kg kilogram kilograma kilogramy kilogramów kilograms kilo kilos kilogramme "
           "kilogrammes kilogramo kilogramos kilogramm",
           "кг килограмм килограмма килограммы килограммов кило", MASS, METRIC),
    WORD(POUND, "lb lbs pound pounds funt funta funty funtów livre livres libra libras",
         "фунты фунт фунта фунтов", text_pound, TEXT_POUND_PART, MASS, US),
    SYMBOL(0.01, "dag deko dekagram dekagramy dekagramów",
           "даг декаграмм декаграмма декаграммы декаграммов", MASS, METRIC | RARE),
    WORD(POUND / 16, "oz ounce ounces uncja uncje uncji uncję once onces onza onzas unze unzen",
         "унции унция унцию унций", text_ounce, TEXT_OUNCE_PART, MASS, US),
    SYMBOL(0.001, "g gram grama gramy gramów grams gramme grammes gramo gramos gramm",
           "г гр грамм грамма граммы граммов", MASS, METRIC),
    SYMBOL(0.000001, "mg miligram miligrama miligramy miligramów milligram milligrams milligramme "
           "milligrammes miligramo miligramos milligramm",
           "мг миллиграмм миллиграмма миллиграммы миллиграммов", MASS, METRIC),

    /* In kelvins. */
    {1, 273.15, "°C C celsius celsjusza", "°C С цельсий цельсия", NULL, 0, TEMPERATURE, METRIC},
    {1, 0, "K kelvin kelvins kelwin kelwina kelwiny kelwinów",
     "К кельвин кельвина кельвины кельвинов", NULL, 0, TEMPERATURE, OTHER},
    {5.0 / 9, 459.67 * (5.0 / 9), "°F F fahrenheit fahrenheita",
     "°F Ф фаренгейт фаренгейта", NULL, 0, TEMPERATURE, US},

    /* In litres. */
    SYMBOL(1000, "m³ m3 kubikmeter", "м³ м3", VOLUME, METRIC),
    WORD(GALLON, "gal gallon gallons galon galona galony galonów galones gallone gallonen",
         "галлоны галлон галлона галлонов", text_gallon, TEXT_GALLON_PART, VOLUME, US),
    SYMBOL(1, "l L litr litra litry litrów litre litres liter liters litro litros",
           "л литр литра литры литров", VOLUME, METRIC),
    WORD(GALLON / 4, "qt quart quarts kwarta kwarty kwart kwartę",
         "кварты кварта кварту кварт", text_quart, TEXT_QUART_PART, VOLUME, US),
    WORD(GALLON / 8, "pt pint pints pinta pinty pintę pinte pintes pintas pinten",
         "пинты пинта пинту пинт", text_pint, TEXT_PINT_PART, VOLUME, US),
    WORD(0.25, "szklanka szklanki szklanek szklankę " FR "tasse tasses " ES "taza tazas " DE "Tasse Tassen",
         "стаканы стакан стакана стаканов", text_metric_cup, TEXT_METRIC_CUP_PART, VOLUME, OTHER),
    WORD(GALLON / 16, "cup cups", "чашки чашка чашку чашек", text_cup, TEXT_CUP_PART, VOLUME, US),
    WORD(GALLON / 128, "floz", NULL, text_fluid_ounce, TEXT_FLUID_OUNCE_PART, VOLUME, US),
    SYMBOL(0.001,
           "ml mL cm³ cm3 mililitr mililitra mililitry mililitrów millilitre millilitres "
           "milliliter milliliters mililitro mililitros",
           "мл см³ см3 миллилитр миллилитра миллилитры миллилитров", VOLUME, METRIC),

    /* In metres per second. */
    SYMBOL(1, "m/s", "м/с", SPEED, OTHER),
    WORD(1852 / 3600.0, "kn kt knot knots węzeł węzła węzły węzłów nœud nœuds noeud noeuds nudo "
         "nudos knoten",
         "узлы узел узла узлов", text_knot, TEXT_KNOT_PART, SPEED, OTHER),
    SYMBOL(MILE / 3600, "mph mi/h", "миль/ч", SPEED, US),
    SYMBOL(1 / 3.6, "km/h kmh kph", "км/ч кмч", SPEED, METRIC),

    SYMBOL(1000000, "km² km2 quadratkilometer", "км² км2", AREA, METRIC),
    SYMBOL(MILE *MILE, "mi² mi2 sqmi", "миль² миль2", AREA, US),
    SYMBOL(10000, "ha hektar hektara hektary hektarów hectare hectares hectarea hectareas",
           "га гектар гектара гектары гектаров", AREA, METRIC),
    WORD(4840 * 36 * INCH * 36 * INCH, "ac acre acres akr akra akry akrów",
         "акры акр акра акров", text_acre, TEXT_ACRE_PART, AREA, US),
    SYMBOL(100, "a ar ara ary arów are ares area areas",
           "ар а ара ары аров сотка сотку сотки соток", AREA, METRIC | RARE),
    SYMBOL(1, "m² m2 quadratmeter", "м² м2", AREA, METRIC),
    SYMBOL(144 * INCH * INCH, "ft² ft2 sqft", "фут² фут2", AREA, US),
    SYMBOL(INCH *INCH, "in² in2 sqin", "дюйм² дюйм2", AREA, US),
    SYMBOL(0.0001, "cm² cm2", "см² см2", AREA, METRIC),

    /* In bytes. Binary sizes are the other group, so each goes to the other. */
    SYMBOL(1099511627776.0, "TiB " FR "Tio", "ТиБ", DATA, US),
    SYMBOL(1e12, "TB " FR "To téraoctet téraoctets terabyte terabytes",
           "ТБ терабайт терабайта терабайты терабайтов", DATA, METRIC),
    SYMBOL(1073741824, "GiB " FR "Gio", "ГиБ", DATA, US),
    SYMBOL(1e9, "GB gigabajt gigabajty gigabajtów gigabyte gigabytes " FR "Go gigaoctet gigaoctets",
           "ГБ гигабайт гигабайта гигабайты гигабайтов", DATA, METRIC),
    SYMBOL(1.25e8, "Gb", "Гбит гигабит гигабита гигабиты гигабитов", DATA, METRIC),
    SYMBOL(1048576, "MiB " FR "Mio", "МиБ", DATA, US),
    SYMBOL(1e6, "MB megabajt megabajty megabajtów megabyte megabytes " FR "Mo mégaoctet mégaoctets",
           "МБ мегабайт мегабайта мегабайты мегабайтов", DATA, METRIC),
    SYMBOL(125000, "Mb", "Мбит мегабит мегабита мегабиты мегабитов", DATA, METRIC),
    SYMBOL(1024, "KiB kiB " FR "Kio", "КиБ", DATA, US),
    SYMBOL(1000, "kB KB kilobajt kilobajty kilobajtów kilobyte kilobytes " FR
           "Ko kilooctet kilooctets",
           "КБ килобайт килобайта килобайты килобайтов", DATA, METRIC),
    SYMBOL(125, "kb", "Кбит килобит килобита килобиты килобитов", DATA, METRIC),
    SYMBOL(1, "B bajt bajta bajty bajtów byte bytes " FR "o octet octets",
           "Б байт байта байты байтов", DATA, METRIC),
    SYMBOL(0.125, "b bit bita bity bitów bits", "бит бита биты битов", DATA, METRIC),

    /* In seconds. A year has 365.25 days. */
    WORD(31557600, "yr year years rok roku lata lat " FR "an ans année années " ES "año años " DE "Jahr Jahre Jahren",
         "годы год года лет", text_year, TEXT_YEAR_PART, TIME, METRIC),
    WORD(604800, "wk week weeks tydzień tygodnia tygodnie tygodni " FR "semaine semaines " ES
         "semana semanas " DE "Woche Wochen",
         "недели неделя неделю недель нед", text_week, TEXT_WEEK_PART, TIME, METRIC),
    WORD(86400, "d day days dzień dnia dni doba doby " FR "jour jours " ES "día días " DE "Tag Tage Tagen",
         "дни день дня дней дн д сутки суток", text_day, TEXT_DAY_PART, TIME, METRIC),
    SYMBOL(3600, "h hr hour hours godz godzina godziny godzin godzinę heure heures hora horas stunde stunden std",
           "ч час часа часы часов", TIME, METRIC),
    SYMBOL(60, "min minute minutes minuta minuty minut minutę minuto minutos minuten",
           "мин минута минуту минуты минут", TIME, METRIC),
    SYMBOL(1, "s sec second seconds sekunda sekundy sekund sekundę seconde secondes segundo "
           "segundos sekunde sekunden",
           "с сек секунда секунду секунды секунд", TIME, METRIC),
    SYMBOL(0.001, "ms millisecond milliseconds milisekunda milisekundy milisekund milliseconde "
           "millisecondes milisegundo milisegundos millisekunde millisekunden",
           "мс миллисекунда миллисекунду миллисекунды миллисекунд", TIME, METRIC),

    /* In joules. */
    SYMBOL(3600000, "kWh", "кВт·ч кВтч", ENERGY, OTHER),
    SYMBOL(1000000, "MJ", "МДж", ENERGY, METRIC),
    SYMBOL(3600, "Wh", "Вт·ч Втч", ENERGY, OTHER),
    SYMBOL(4184, "kcal Cal kilokaloria kilokalorie kilokalorii kilocalorie kilocalories "
           "kilocaloría kilocalorías kilokalorien",
           "ккал килокалория килокалорию килокалории килокалорий", ENERGY, US),
    SYMBOL(1055.05585262, "BTU Btu", NULL, ENERGY, US),
    SYMBOL(1000, "kJ", "кДж", ENERGY, METRIC),
    SYMBOL(4.184, "cal kaloria kalorie kalorii calorie calories caloría calorías kalorien",
           "кал калория калорию калории калорий", ENERGY, US),
    SYMBOL(1, "J joule joules dżul dżula dżule dżuli julio julios",
           "Дж джоуль джоуля джоули джоулей", ENERGY, METRIC),

    /* In watts. A horsepower lifts 550 pounds by a foot in a second, the metric one 75 kg by a
     * metre. */
    SYMBOL(1000000, "MW", "МВт мегаватт мегаватта мегаватты", POWER, METRIC),
    SYMBOL(1000, "kW kilowat kilowaty kilowatów kilowatt kilowatts kilovatio kilovatios",
           "кВт киловатт киловатта киловатты киловаттов", POWER, METRIC),
    SYMBOL(550 * 12 * INCH * POUND * GRAVITY, "hp", NULL, POWER, US),
    WORD(75 * GRAVITY, "KM " DE "PS Pferdestärke Pferdestaerke Pferdestärken Pferdestaerken caballo caballos " FR "ch " ES "CV", "лс", text_metric_hp,
         TEXT_METRIC_HP_PART, POWER, OTHER),
    SYMBOL(1, "W wat wata waty watów watt watts vatio vatios",
           "Вт ватт ватта ватты ваттов", POWER, METRIC),

    /* In pascals. */
    SYMBOL(101325, "atm atmosphère atmosphères atmósfera atmósferas atmosphäre atmosphären",
           "атм атмосфера атмосферу атмосферы атмосфер", PRESSURE, OTHER),
    SYMBOL(100000, "bar bars bares", "бар бара бары баров", PRESSURE, METRIC),
    SYMBOL(POUND *GRAVITY / (INCH * INCH), "psi", NULL, PRESSURE, US),
    SYMBOL(1000, "kPa", "кПа", PRESSURE, METRIC),
    SYMBOL(133.322387415, "mmHg", "мм\u00A0рт\u00A0ст ммртст", PRESSURE, OTHER),
    SYMBOL(100, "hPa mbar", "гПа мбар", PRESSURE, METRIC),
    SYMBOL(1, "Pa paskal paskale paskali pascal pascals pascales",
           "Па паскаль паскаля паскали паскалей", PRESSURE, METRIC),

    /* In degrees. */
    WORD(360, "turn turns obrót obrotu obroty obrotów " FR "tour tours " ES "vuelta vueltas " DE "Umdrehung Umdrehungen",
         "обороты оборот оборота оборотов", text_turn, TEXT_TURN_PART, ANGLE, METRIC | RARE),
    SYMBOL(180 / PI, "rad radian radians radiana radiany radianów radianes",
           "рад радиан радиана радианы радианов", ANGLE, METRIC),
    SYMBOL(1, "° deg degree degrees stopień stopnia stopnie stopni degré degrés grado grados Grad",
           "° град градус градуса градусы градусов", ANGLE, METRIC),
    SYMBOL(0.9, "grad gon", "гон", ANGLE, METRIC | RARE),
};

const int UNIT_COUNT = sizeof UNITS / sizeof *UNITS;

const uint8_t KIND_NAMES[KINDS] = {
    TEXT_LENGTH, TEXT_MASS, TEXT_TEMPERATURE, TEXT_VOLUME, TEXT_SPEED,    TEXT_AREA,
    TEXT_DATA,   TEXT_TIME, TEXT_ENERGY,      TEXT_POWER,  TEXT_PRESSURE, TEXT_ANGLE,
};
