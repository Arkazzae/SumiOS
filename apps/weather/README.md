# Weather

The next 24 hours, 7 days and the air of up to 8 places, from [Open-Meteo](https://open-meteo.com/). Temperatures are in Celsius and hours are in the time of the place.

| Key | Hours | 7 days | Air | Places |
| --- | --- | --- | --- | --- |
| Up, down | The view before or after | The same | The same | The same |
| Left, right | An hour | A day | | Choose a place |
| Enter | Download | Download | Download | Show the place, and download it when there is no forecast or it is older than an hour |
| Backspace | | | | Remove the place, but never the last one |
| Esc | Back to now, then close | Close | Close | Close |

A letter in any view starts a search. It looks through 22 built-in cities first, without case and accents. The last row searches the internet. A place you choose goes to the front of the list, and a ninth pushes out the last.

## What it shows

**Hours.** The hill is the temperature of 24 hours, and the blue in it is the chance of rain or snow. The sky follows the real sunrise and sunset, and the coast is always the same: a lighthouse for Gdańsk and Gdynia, hills for Zakopane and places from 600 m up, a city for the rest. The line under the temperature names the next change:

- Rain, snow or a storm *falls* in an hour when the [WMO code](https://open-meteo.com/en/docs) of that hour says so. The chance does not count. Codes 71 to 77, 85 and 86 are snow, 95 and above a storm, all others from 50 up rain.
- While it falls, the line gives the first hour in which it is over or turns into another of the three. Otherwise it gives the first hour in which one of them begins.
- Without such a change within the 24 hours on the hill, it is the word for now.

**7 days.** The highest and the lowest temperature, the chance of rain or snow and the strongest wind in km/h. After midnight the days of the last download are 6.

**Air.** The [European index](https://open-meteo.com/en/docs/air-quality-api): good to 20, fair to 40, moderate to 60, poor to 80, very poor to 100, extremely poor above. A bar is full at 50 µg/m³ of PM2.5, 100 of PM10, 120 of NO2 and 130 of ozone. Below are the four strongest kinds of pollen, in levels from 1, low, to 4, very high:

| Grains in m³, from | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- |
| Birch | 1 | 11 | 70 | 300 |
| Alder | 1 | 11 | 70 | 250 |
| Grass | 1 | 20 | 50 | 150 |
| Mugwort | 1 | 6 | 15 | 50 |
| Ragweed | 1 | 6 | 11 | 40 |
| Olive | 1 | 51 | 201 | |

The first five are the [classes of MeteoSwiss](https://www.meteoswiss.admin.ch/dam/jcr:43b4f361-8bc1-4af7-a232-c126de0f2f80/Belastungsklassen-der-allergenen-Pollenarten_E.pdf). Olive has the three classes of the Spanish network REA, as [quoted here](https://doi.org/10.3390/atmos15091087). Both are made for the average of a day, and the app has the count of one hour, so take the level as a hint. There is no pollen data outside Europe.

## What is sent, and when

Nothing is sent without Enter.

| Enter | Host | What it gets |
| --- | --- | --- |
| For a download | `api.open-meteo.com`, then `air-quality-api.open-meteo.com` | The coordinates of the place |
| After that, when a row of Places has no forecast or one whose first hour is 2 hours old | `api.open-meteo.com` | The coordinates of all other places of the list, in one request |
| On "Search the internet" | `geocoding-api.open-meteo.com` | The name you typed and the language |

The request for the other places is left out when there is no network, no permission or the service has had too many requests. If it fails, the rows keep what they had, and nothing is said.

After a download the app also asks the [system](../../docs/reference/weather.md) for the six hours that Home shows. That sends the same coordinates once more. The name of a place stays on the device.

The owner has to allow the three hosts first, in the [USB Portal](../../targets/s3/net/README.md) under **Settings → App accounts**. Until then the app says so and where to do it.

## What is kept

The whole forecast of one place, and for each place of the list one day in steps of two hours, which is what Places shows. That is 1,112 bytes with 8 places. A failed download leaves it as it is. The view of 24 hours works for a day without a download, then the forecast is too old. Without a set clock the app cannot tell which hour is now and shows none.

## Limits

- The shift from UTC comes with the download. When the clocks change in the place, later hours are off by one until the next download.
- Near the poles, when there is no sunrise, the app decides by the half of the year between polar day and night.
- Names in alphabets that the fonts lack show as boxes. The search asks for names in the language of the device.
- The line about pollen that returns in February shows from September to January.

## Sources

- [Weather data by Open-Meteo.com](https://open-meteo.com/), under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The app rounds the values and draws the scenery. It uses the free service, which is for non-commercial use. See the [terms](https://open-meteo.com/en/terms) before you distribute a commercial build.
- Air quality and pollen: METEO FRANCE, Institut national de l'environnement industriel et des risques (Ineris), Aarhus University, Norwegian Meteorological Institute (MET Norway), Jülich Institut für Energie- und Klimaforschung (IEK), Institute of Environmental Protection – National Research Institute (IEP-NRI), Koninklijk Nederlands Meteorologisch Instituut (KNMI), Nederlandse Organisatie voor toegepast-natuurwetenschappelijk onderzoek (TNO), Swedish Meteorological and Hydrological Institute (SMHI), Finnish Meteorological Institute (FMI), Italian National Agency for New Technologies, Energy and Sustainable Economic Development (ENEA) and Barcelona Supercomputing Center (BSC) (2022): [CAMS European air quality forecasts](https://ads.atmosphere.copernicus.eu/datasets/cams-europe-air-quality-forecasts?tab=overview), ENSEMBLE data. Copernicus Atmosphere Monitoring Service (CAMS) Atmosphere Data Store (ADS). Outside Europe the values come from the [global forecasts](https://ads.atmosphere.copernicus.eu/datasets/cams-global-atmospheric-composition-forecasts?tab=overview) of CAMS.
- Location data based on [GeoNames](https://www.geonames.org/), under CC BY 4.0.
