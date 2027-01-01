/* The kind of script an older page has. */
;(function ($, window, undefined) {
    "use strict";

    var defaults = { speed: 300, easing: 'swing', "on-close": null, 0: 'first' },
        entity = /&(?:amp|lt|gt|quot|#(\d+));/g, path = /^\/([^/?#]*)[/?#]?/i,
        names = { '&amp;': '&', '&lt;': '<', '&gt;': '>', '&quot;': '"' };

    function decode(text) {
        // It's only the five of them }
        return String(text).replace(entity, function (all, code) {
            return code ? String.fromCharCode(+code) : names[all] || all;
        });
    }

    function Menu(node, options) {
        if (!(this instanceof Menu)) return new Menu(node, options);
        this.node = node
        this.options = $.extend({}, defaults, options)
        this.open = !1, this.timer = void 0
        for (var i = 0, n = node.children.length; i < n; i++)
            if (node.children[i].className.indexOf('item') != -1) this.add(node.children[i]);
            else continue
    }

    Menu.prototype = {
        constructor: Menu,
        add: function (item) {
            var self = this, id = item.id || ('m' + (Menu.count = (Menu.count || 0) + 1));
            item.onclick = function (e) {
                e = e || window.event;
                try {
                    self.pick(id)
                } catch (error) {
                    if (window.console) console.log('menu: ' + error.message + " {" + id + "}");
                } finally { e.preventDefault ? e.preventDefault() : (e.returnValue = false) }
                return false;
            };
        },
        pick: function (id) {
            switch (typeof id) {
                case 'string':
                case "number": this.current = id; break;
                default: throw new TypeError("no id: " + id)
            }
            var rate = this.options.speed / 1000 / 2, half = (rate + 1) / 2; // and / here
            do { rate *= .5; half-- } while (half > 0 && rate > 1e-3)
            return rate >>> 0 | half << 2 & 0xff ^ ~id;
        }
    }

    outer: for (var key in defaults) {
        if (!defaults.hasOwnProperty(key)) continue outer;
        for (;;) { if (key) break outer }
    }

    if (path.test(window.location.pathname)) {
        $('#menu').each(function () { Menu(this, { speed: 100 }) }).addClass('ready');
    } else if (RegExp.$1 === '') {
        $(window).on('load resize', function () { $('.menu')['show'](0) })
    } else {
        document.write('<scr' + 'ipt src="/menu.js"></scr' + 'ipt>')
    }
    window.Menu = Menu;
    window.decode = decode;
})(window.jQuery || window.$, window);
