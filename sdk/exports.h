/* Every function that an app calls in the system, in the order of the system's table.
 *
 * An installed app finds a function by its place here. A new one goes to the end, and nothing is ever
 * moved, replaced or taken away. Until SumiOS 1.0 that is a habit, from then on a promise. An app
 * that needs a longer table than the system has is refused.
 *
 * Whoever includes this defines EXPORT(name) first. There is no include guard on purpose. */

/* Drawing. */
EXPORT(gfx_rgb)
EXPORT(gfx_grey)
EXPORT(gfx_surface_init)
EXPORT(gfx_surface_clip)
EXPORT(gfx_surface_clean)
EXPORT(gfx_clear)
EXPORT(gfx_blend_row)
EXPORT(gfx_rect)
EXPORT(gfx_round)
EXPORT(gfx_image)
EXPORT(gfx_icon)
EXPORT(gfx_polygon)
EXPORT(gfx_polyline)
EXPORT(gfx_circle)
EXPORT(gfx_arc)
EXPORT(gfx_utf8)
EXPORT(gfx_text_width)
EXPORT(gfx_text_fit)
EXPORT(gfx_text)
EXPORT(gfx_text_ellipsis)
EXPORT(gfx_number)
EXPORT(gfx_number_width)

/* The system. */
EXPORT(os_font)
EXPORT(os_typing)
EXPORT(os_time)
EXPORT(os_save)
EXPORT(os_load)
EXPORT(os_card)
EXPORT(os_tone)
EXPORT(os_tilt)
EXPORT(os_random)
EXPORT(os_error)
EXPORT(os_open)
EXPORT(os_read)
EXPORT(os_write)
EXPORT(os_seek)
EXPORT(os_close)
EXPORT(os_folder_open)
EXPORT(os_folder_next)
EXPORT(os_folder_close)
EXPORT(os_look)
EXPORT(os_make_folder)
EXPORT(os_rename)
EXPORT(os_remove)
EXPORT(os_space)

/* The part of the C library that needs the system. The rest, such as memcpy, is in the chip's ROM. */
EXPORT(snprintf)
EXPORT(vsnprintf)
EXPORT(strtol)
EXPORT(strtoul)
EXPORT(strtod)

EXPORT(sinf)
EXPORT(cosf)
EXPORT(tanf)
EXPORT(asinf)
EXPORT(acosf)
EXPORT(atanf)
EXPORT(atan2f)
EXPORT(sqrtf)
EXPORT(hypotf)
EXPORT(powf)
EXPORT(expf)
EXPORT(logf)
EXPORT(log10f)
EXPORT(log2f)
EXPORT(fmodf)
EXPORT(floorf)
EXPORT(ceilf)
EXPORT(truncf)
EXPORT(roundf)
EXPORT(lroundf)

EXPORT(sin)
EXPORT(cos)
EXPORT(tan)
EXPORT(asin)
EXPORT(acos)
EXPORT(atan)
EXPORT(atan2)
EXPORT(sqrt)
EXPORT(hypot)
EXPORT(pow)
EXPORT(exp)
EXPORT(log)
EXPORT(log10)
EXPORT(log2)
EXPORT(fmod)
EXPORT(floor)
EXPORT(ceil)
EXPORT(trunc)
EXPORT(round)
EXPORT(lround)
EXPORT(os_language)
EXPORT(os_city_name)
EXPORT(os_city_offset)
EXPORT(os_city_find)

/* Sound that goes on after the app is closed. */
EXPORT(os_play)
EXPORT(os_playing)
EXPORT(os_pause)
EXPORT(os_step)
EXPORT(os_play_seek)
EXPORT(os_stop)

/* Interface 3. */
EXPORT(os_forget)
EXPORT(os_zone_offset)
EXPORT(gfx_surface_dirty)

/* Interface 4. */
EXPORT(os_weather_request)
EXPORT(os_weather_read)
EXPORT(os_play_album)
EXPORT(os_play_compact)
EXPORT(os_chat_settings)
EXPORT(os_chat_send)
EXPORT(os_chat_read)
EXPORT(os_chat_cancel)
EXPORT(os_chat_select)
EXPORT(os_vpn_status)
EXPORT(os_vpn_connect)
EXPORT(os_vpn_disconnect)
EXPORT(os_vpn_forget)
EXPORT(os_vpn_start)
EXPORT(os_vpn_mode)

/* Optional services. The loader checks the highest slot used by a package. */
EXPORT(os_request)
EXPORT(os_response)
EXPORT(os_cancel)
EXPORT(os_voice)
EXPORT(os_record)
EXPORT(os_replay)
EXPORT(os_ir)
EXPORT(os_hid)
EXPORT(os_hid_state)
EXPORT(os_hid_send)
EXPORT(os_turn)
EXPORT(os_entropy)
EXPORT(os_derive)
EXPORT(os_derived)
EXPORT(os_seal)
EXPORT(os_unseal)
EXPORT(os_totp_mac)

/* One HTTPS request to the hosts that app.json declares. */
EXPORT(os_http)
EXPORT(os_http_read)
EXPORT(os_account)

/* Notes that the system plays. */
EXPORT(os_notes)

/* The block of a large app. */
EXPORT(os_memory)

/* Optional system step counter. */
EXPORT(os_steps)

/* Bounded HTTPS responses in pieces. */
EXPORT(os_http_stream)

/* Notifications, also for a later time. */
EXPORT(os_notify)
EXPORT(os_notify_cancel)

/* A file in the app made for it. */
EXPORT(os_opener)
EXPORT(os_open_with)
EXPORT(os_opened)

/* Let the display finish reading the preceding frame. */
EXPORT(os_frame_acquire)
EXPORT(os_frame_bgr555)
EXPORT(os_frame_ready)

/* The other table of an app. */
EXPORT(os_become)
EXPORT(os_became)

/* Data of an app in flash. */
EXPORT(os_flash_room)
EXPORT(os_flash_start)
EXPORT(os_flash_add)

/* What one table of an app keeps for the other. */
EXPORT(os_become_with)
EXPORT(os_kept)
