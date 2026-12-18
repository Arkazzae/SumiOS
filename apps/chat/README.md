# AI Chat on Cardputer ADV

Copy [chat.txt](../../examples/chat.txt) to the root of the microSD card as `/chat.txt`.
Edit it on your computer. Keep only the sections you use. Replace the sample model IDs
with ones your server or provider offers and replace the placeholders locally.
For example, for Ollama on your LAN and a custom OpenAI-compatible server, use

```ini
[ollama]
url=http://192.168.1.20:11434/v1/chat/completions
model=qwen3:8b

[custom]
url=https://example.test/v1/chat/completions
model=your-model
key=YOUR_API_KEY
```

- Use a full endpoint with a path, without query or fragment. Custom uses HTTPS.
  Its key is optional. Ollama takes no key. HTTP is allowed only with a private IPv4
  address for Ollama. On HTTP the LAN can see your messages.
- For `[google]` (Gemini), `[openai]` (GPT) or `[anthropic]`, give just `model=`
  and `key=` in that order. The system supplies the HTTPS endpoint.
- Use ASCII with LF or CRLF and no spaces in the fields. Keep the whole file under
  4096 bytes and each section under 768. URLs can have 255 bytes, models 95 and keys 383.
- **The card stores the key and conversations unencrypted.** Anyone with physical
  access to the card and potentially untrusted apps can read them. Use a separate
  key with spending limits. Never commit your own file. Only send text you are
  comfortable sharing with the selected provider.

Join Wi-Fi, insert the card and open AI Chat. Without a saved selection the first
valid profile wins in order of Custom, Ollama, Google Gemini, OpenAI GPT and Anthropic.
Press Tab and choose Chat settings, then Provider to switch. Enter on Address, Model
or Key opens setup help. Enter again reloads settings. Appearance toggles the theme.

Enter sends or retries a question. Esc stops an in-flight reply. Fn with the arrows
moves the cursor or scrolls the transcript while typing. Tab opens chats and cancels
a pending request. In the list, N starts a new chat, Enter opens the selection and
Backspace or Delete followed by Enter removes it.

The last three chats per provider live under `/chat/`. Delete one to free a slot.
Each stores up to 16 exchanges within 5120 bytes. The oldest pairs roll off first.
A question fits 512 UTF-8 bytes and a reply fits 2047. Each request includes the
question and up to five recent pairs within 2048 bytes. Changing the endpoint or
model requires a new chat. A card error leaves the unsaved conversation in memory
until you leave the app or change provider. Drafts are temporary.

The host test uses the stage fixture without credentials or network requests.

```sh
make build/host/app_chat && build/host/app_chat
```
