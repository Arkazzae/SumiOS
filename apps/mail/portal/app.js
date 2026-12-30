// The Mail window in the Portal: the inbox the device read, one message, stars and new messages.
// The device talks to the mail servers. It sends only when the account allows sending.
'use strict'

const { t, h, el, label, button, rows, run } = ui
const TEXTS = {
  en: { title: 'Mailbox', compose: 'Compose', inbox: 'Inbox', stars: 'Starred', unread: 'Unread', message: 'Message',
    ask: 'Send this message to {to}?', sent: 'Message sent.', unsure: 'Delivery unconfirmed. Check Sent before retrying.',
    reply: 'Reply', to: 'To', subject: 'Subject', send: 'Send', star: 'Star message', unstar: 'Unstar message', cancel: 'Cancel' },
  pl: { title: 'Skrzynka', compose: 'Napisz', inbox: 'Odebrane', stars: 'Oznaczone', unread: 'Nieprzeczytane', message: 'Treść wiadomości',
    ask: 'Wysłać wiadomość do {to}?', sent: 'Wiadomość została wysłana.', unsure: 'Brak potwierdzenia wysyłki. Sprawdź folder Wysłane przed ponowną próbą.',
    reply: 'Odpowiedz', to: 'Do', subject: 'Temat', send: 'Wyślij', star: 'Oznacz gwiazdką', unstar: 'Usuń gwiazdkę', cancel: 'Anuluj' },
  ru: { title: 'Почта', compose: 'Написать', inbox: 'Входящие', stars: 'Отмеченные', unread: 'Новые', message: 'Текст письма',
    ask: 'Отправить письмо на {to}?', sent: 'Письмо отправлено.', unsure: 'Отправка не подтверждена. Проверьте папку «Отправленные», прежде чем повторять.',
    reply: 'Ответить', to: 'Кому', subject: 'Тема', send: 'Отправить', star: 'Отметить звёздочкой', unstar: 'Снять звёздочку', cancel: 'Отмена' },
  es: { title: 'Buzón', compose: 'Redactar', inbox: 'Recibidos', stars: 'Destacados', unread: 'No leídos', message: 'Mensaje',
    ask: '¿Enviar este mensaje a {to}?', sent: 'Mensaje enviado.', unsure: 'Envío sin confirmar. Mira en Enviados antes de reintentarlo.',
    reply: 'Responder', to: 'Para', subject: 'Asunto', send: 'Enviar', star: 'Destacar mensaje', unstar: 'Quitar de destacados', cancel: 'Cancelar' },
  fr: { title: 'Messagerie', compose: 'Écrire', inbox: 'Réception', stars: 'Favoris', unread: 'Non lus', message: 'Message',
    ask: 'Envoyer ce message à {to} ?', sent: 'Message envoyé.',
    unsure: 'Envoi non confirmé. Vérifiez le dossier des messages envoyés avant de réessayer.', reply: 'Répondre', to: 'À', subject: 'Objet',
    send: 'Envoyer', star: 'Ajouter aux favoris', unstar: 'Retirer des favoris', cancel: 'Annuler' },
  de: { title: 'Postfach', compose: 'Verfassen', inbox: 'Posteingang', stars: 'Markiert', unread: 'Ungelesen', message: 'Nachricht',
    ask: 'Diese Nachricht an {to} senden?', sent: 'Nachricht gesendet.',
    unsure: 'Zustellung unklar. Prüfe vor dem erneuten Senden den Ordner „Gesendet“.', reply: 'Antworten', to: 'An', subject: 'Betreff',
    send: 'Senden', star: 'Nachricht markieren', unstar: 'Markierung entfernen', cancel: 'Abbrechen' },
}
const SEND_MAX = 5900 // Bytes of a message with its first line, as the service takes them.
const initial = name => label([...name][0]?.toUpperCase() || '·', 'avatar hue-' + (name.charCodeAt(0) % 5))

// A row is: sender, subject, time, marks (u unread, * starred), address, reference.
ui.start(TEXTS, async () => {
  const mail = ui.reader({
    items: rows(await sumi.service('list')),
    tabs: [[t('inbox'), ''], [t('stars'), '*'], [t('unread'), 'u']],
    has: (r, mark) => r[3].includes(mark),
    entry: r => [initial(r[0]), el('svc-main', h('strong', { text: r[0] }), label(r[1])), label(r[2], 'svc-date')],
    dress(row, r) {
      row.classList.toggle('unread', r[3].includes('u'))
      row.append(star(r))
    },
    open: read,
  })
  mail.filters.prepend(button(t('compose'), async () => { if (await ui.leave()) compose() }, 'primary'))

  function star(r) {
    const on = r[3].includes('*')
    const b = button(on ? '★' : '☆', () => run(async () => {
      await sumi.service('star', r[5] + '\t' + Number(!on))
      r[3] = on ? r[3].replace('*', '') : r[3] + '*'
      mail.draw()
      if (b.isConnected) b.replaceWith(star(r))
    }), 'star' + (on ? ' on' : ''))
    b.setAttribute('aria-label', t(on ? 'unstar' : 'star'))
    return b
  }

  async function read(r) {
    const text = await sumi.service('read', r[5])
    r[3] = r[3].replace('u', '')
    mail.detail(r, [star(r), button(t('reply'), () => compose(r))], h('h2', { text: r[1] }),
      el('svc-byline', initial(r[0]), label([r[0], r[4], r[2]].filter(Boolean).join(' · '))),
      h('div', { class: 'svc-copy', text: text || t('noText') }))
  }

  function compose(r) {
    const to = h('input', { type: 'email', name: 'to', required: true, maxlength: 150, value: r?.[4] || '' })
    const subject = h('input', { name: 'subject', maxlength: 140, required: true,
      value: r ? 'Re: ' + r[1].replace(/^re:\s*/i, '') : '' })
    const text = h('textarea', { name: 'text', required: true, maxlength: 3500, 'aria-label': t('message') })
    async function send() {
      const data = [to.value, subject.value, r?.[5] || ''].join('\t') + '\n' + text.value
      if (new TextEncoder().encode(data).length > SEND_MAX || subject.value.includes('\t')) return ui.say(t('limit'))
      if (!await sumi.confirm(t('ask', { to: to.value }), { ok: t('send') })) return
      run(async () => {
        try {
          await sumi.service('send', data)
        } catch (e) {
          // Refused before anything left. After any other failure the message may be on its way.
          if (e.code === -4 || !['failed', 'closed'].includes(e.word)) throw e
          return t('unsure')
        }
        ui.edited(false)
        mail.back()
        return t('sent')
      })
    }
    const form = ui.form('compose', send, t('send'), submit => [h('h2', { text: t(r ? 'reply' : 'compose') }),
      h('label', {}, t('to'), to), h('label', {}, t('subject'), subject), text,
      el('svc-actions', button(t('cancel'), () => mail.back()), submit)])
    form.addEventListener('input', () => ui.edited(true))
    mail.detail(null, [], form)
    ;(r ? text : to).focus()
  }
})
