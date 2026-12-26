# Radio

Use Left and Right to turn the dial. Enter plays or pauses a station.

## Stations

[stations.m3u](stations.m3u) sets the default dial order for every language. Edit this file
to change the bundled list. Both the simulator and device builds embed it automatically.
Radio copies it to `/radio/stations.m3u` on first launch and uses the built-in list without
a card. An existing playlist takes priority, even after an update. To try the new defaults,
close Radio, rename your playlist to `stations-old.m3u` and reopen Radio.

Use UTF-8 and up to 32 direct MP3 streams. Put the name and URL on separate lines.

```m3u
#EXTINF:-1,BBC World Service
http://stream.live.vc.bbcmedia.co.uk/bbc_world_service
```

Known stations keep their artwork when reordered. Other stations show their first letter.

## Album covers

Press **C** to open Album covers. Enter confirms the change. Esc leaves the setting alone.
Covers start off. Radio saves your choice on the device.

While Radio is open with covers enabled, it looks up the playing station’s ICY song title
when it has the form `Artist - Title`. The search sends those words to
[MusicBrainz](https://musicbrainz.org/doc/MusicBrainz_API/Search) over HTTPS. Radio does
not attach the station address, credentials or a device identifier. The text comes from
the station, so enable this only for stations you trust. The
[Cover Art Archive](https://musicbrainz.org/doc/Cover_Art_Archive/API) receives a release
group ID. Internet Archive serves the thumbnail. As with other web requests, these
services can see your IP address.

Only the middle cover changes. The first search result can belong to another edition.
Radio keeps one cover in RAM and releases it on close. It keeps the station picture if
the title, network, memory or thumbnail is unavailable, including for unsupported JPEGs.
Playback continues after you close Radio. Cover searches stop.

With covers enabled, Radio starts the next station with a 16 KiB audio buffer to leave
room for HTTPS. If you enable covers while listening, the current station keeps its
buffer. Switch stations to apply the smaller buffer if covers cannot load. Disabling
covers restores the usual buffer preference on the next station change. A station
that uses HTTPS itself may leave too little memory for a second secure connection.
