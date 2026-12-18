# Weather

Left and right choose one of 22 cities. Enter requests six hours of [Open-Meteo](https://open-meteo.com/en/docs) data over HTTPS. The request sends the selected coordinates. Gdańsk is the initial choice. There is no location lookup. The forecast uses Celsius and the clock's local time zone. Six columns each show the time, temperature and chance of precipitation. The current hour is highlighted. The coastal scene illustrates the forecast condition. Its lighting follows approximate solar time at the selected longitude. Sunrise and sunset are illustrative. The city picker always shows a sunset.

The system keeps the last successful reply for offline use and shares it with the Weather home screen. A failed refresh leaves the previous forecast in place. Home shows a prompt when the forecast expires. If the device clock is unset, Weather hides the saved hours until it can check their age. Open Weather and press Enter to update it.

The two functions in [weather.h](../../sdk/include/sumios/weather.h) require app interface 4. The system owns the download so the app can close while it runs.

Weather data by [Open-Meteo](https://open-meteo.com/), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The app rounds temperatures and draws the scenery. This build uses the public non-commercial endpoint. See the [API terms](https://open-meteo.com/en/terms) before distributing a commercial build.
