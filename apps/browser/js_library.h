/* L(what it is called in C, its name, `length`, its text from the bracket on). Made from
 * js_library.js by tests/js/tables.py. */
/* clang-format off */
L(primitive, NAME_EMPTY, 2,
  "(v,a){let f=v[$v];if(f!=null){let r=A(f,v,a);if(!P(r))return r}else for(let i=0;i<2;i++){l"
  "et f=(a==='string')===!i?v.toString:v.valueOf;if(B(f)){let r=A(f,v);if(!P(r))return r}}C(3"
  "1)}")
L(fields, NAME_EMPTY, 2,
  "(o,a){for(let i=0;i<a.length;i+=2){let f=a[i+1];G(o,a[i],f&&A(f,o))}}")
L(base, NAME_EMPTY, 0,
  "(){}")
L(derived, NAME_EMPTY, 0,
  "(...a){super(...a)}")
L(gather, NAME_EMPTY, 2,
  "(i,a){let b=[];for(let r;!(r=A(a,i)).done;)b[b.length]=r.value;return b}")
L(result, NAME_EMPTY, 1,
  "(r){return{done:r.done,value:r.value}}")
L(join, NAME_EMPTY, 2,
  "(a,b){let c='';if(Z(a))try{for(let i=0;i<a.length;i++){let v=a[i];if(i)c+=b;if(v!=null)c+="
  "`${v}`}}finally{Z()}return c}")
L(copy, NAME_EMPTY, 2,
  "(o,v){let k=E(v);for(let i=0;i<k.length;i++)G(o,k[i],v[k[i]]);return o}")
L(others, NAME_EMPTY, 2,
  "(v,a){let k=E(v),o={};next:for(let i=0;i<k.length;i++){for(let j=0;j<a.length;j++)if(a[j]="
  "==k[i])continue next;G(o,k[i],v[k[i]])}return o}")
L(instance, NAME_EMPTY, 2,
  "(v,f){return!!f[$t](v)}")
L(list, NAME_EMPTY, 1,
  "(v){let a=[],n=v.length;for(let i=0;i<n;i++)a[i]=v[i];return a}")
L(bind, A_bind, 1,
  "(o,...a){let f=this;if(!B(f))C(14,f);return function(...b){if(new.target)return new f(...a"
  ",...b);return A($q,f,o,a.length?[...a,...b]:b)}}")
L(create, A_create, 2,
  "(a,b){let o=$u(a);return b===undefined?o:$s(o,b)}")
L(define_all, A_defineProperties, 2,
  "(o,a){let k=E(a);for(let i=0;i<k.length;i++)$r(o,k[i],a[k[i]]);return o}")
L(values, A_values, 1,
  "(o){let k=E(o),a=[];for(let i=0;i<k.length;i++)a[i]=o[k[i]];return a}")
L(entries, A_entries, 1,
  "(o){let k=E(o),a=[];for(let i=0;i<k.length;i++)a[i]=[k[i],o[k[i]]];return a}")
L(assign, A_assign, 2,
  "(o,...a){for(let i=0;i<a.length;i++){let v=a[i];if(v==null)continue;let k=E(v);for(let j=0"
  ";j<k.length;j++)o[k[j]]=v[k[j]]}return o}")
L(push_on, A_push, 1,
  "(...a){let n=this.length>>>0;for(let i=0;i<a.length;i++)this[n++]=a[i];return this.length="
  "n}")
L(same, A_is, 2,
  "(a,b){return a===b?a!==0||1/a===1/b:a!==a&&b!==b}")
L(describe_all, A_getOwnPropertyDescriptors, 1,
  "(o){let k=$L(o),a={};for(let i=0;i<k.length;i++)G(a,k[i],$M(o,k[i]));return a}")
L(for_each, A_forEach, 1,
  "(f,o){for(let i=0;i<this.length;i++)if(i in this)A(f,o,this[i],i,this)}")
L(map, A_map, 1,
  "(f,o){let a=[],n=this.length;for(let i=0;i<n;i++)if(i in this)a[i]=A(f,o,this[i],i,this);a"
  ".length=n;return a}")
L(filter, A_filter, 1,
  "(f,o){let a=[];for(let i=0;i<this.length;i++)if(i in this){let v=this[i];if(A(f,o,v,i,this"
  "))a[a.length]=v}return a}")
L(reduce, A_reduce, 1,
  "(f,v){let i=0;if(arguments.length<2){while(i<this.length&&!(i in this))i++;if(i>=this.leng"
  "th)C(32);v=this[i++]}for(;i<this.length;i++)if(i in this)v=A(f,undefined,v,this[i],i,this)"
  ";return v}")
L(reduce_right, A_reduceRight, 1,
  "(f,...v){let n=this.length-1;return this.slice().reverse().reduce((v,x,i)=>f(v,x,n-i,this)"
  ",...v)}")
L(swap, NAME_EMPTY, 4,
  "(a,b,c,d){let s=`${a}`,e=I(b),f=B(c);if(e==null)b=`${b}`;else d=e;if(!f)c=`${c}`;let g='',"
  "h=0,j=0;for(let m;m=H(b,s,j);){let i=m.index;j=i+m[0].length;g+=D(s,h,i)+(f?`${c(...m,i,s)"
  "}`:$w(c,m));h=j;if(h===i)j++;if(!d)break}return g+D(s,h)}")
L(replace, A_replace, 2,
  "(a,b){return $a(this,a,b)}")
L(replace_all, A_replaceAll, 2,
  "(a,b){return $a(this,a,b,true)}")
L(find_all, NAME_EMPTY, 3,
  "(a,s,b){let c=[];for(let m,d=0;m=H(a,s,d);){c[c.length]=b?m[0]:m;d=m.index+(m[0].length||1"
  ")}return c}")
L(match, A_match, 1,
  "(a){let s=`${this}`;if(I(a)==null)a=new V(a);if(!I(a))return H(a,s,0);let b=$b(a,s,true);r"
  "eturn b.length?b:null}")
L(match_all, A_matchAll, 1,
  "(a){if(I(a)==null)a=new V(a,'g');return A($x,$b(a,`${this}`))}")
L(search, A_search, 1,
  "(a){let m=H(I(a)==null?new V(a):a,`${this}`,0);return m?m.index:-1}")
L(split, A_split, 2,
  "(a,b){let s=`${this}`,c=[];let d=0,e=0;for(let m;m=H(a,s,e);){let i=m.index,f=i+m[0].lengt"
  "h;if(i>=s.length&&d<i)break;if(f===d){if(!s)return c;e=i+1;continue}m[0]=D(s,d,i);for(let "
  "i=0;i<m.length;i++)c[c.length]=m[i];d=e=f}c[c.length]=D(s,d);if(b>=0&&b<c.length)c.length="
  "b;return c}")
L(regex_text, A_toString, 0,
  "(){return`/${this.source}/${this.flags}`}")
L(seek, NAME_EMPTY, 4,
  "(a,f,o,b){for(let i=0;i<a.length;i++)if(!A(f,o,a[i],i,a)===!!b)return i;return-1}")
L(find, A_find, 1,
  "(f,o){return this[Q(this,f,o)]}")
L(find_index, A_findIndex, 1,
  "(f,o){return Q(this,f,o)}")
L(some, A_some, 1,
  "(f,o){return Q(this,f,o)>=0}")
L(every, A_every, 1,
  "(f,o){return Q(this,f,o,true)<0}")
L(last_index_of, A_lastIndexOf, 1,
  "(v){let i=this.length;while(i--&&this[i]!==v);return i}")
L(fill, A_fill, 1,
  "(v,a=0,b=this.length){for(;a<b;a++)this[a]=v;return this}")
L(flat, A_flat, 0,
  "(a=1){let b=[];for(let i=0;i<this.length;i++)if(i in this){let v=this[i];b=b.concat(a>0&&W"
  "(v)?v.flat(a-1):[v])}return b}")
L(flat_map, A_flatMap, 1,
  "(f,o){return this.map(f,o).flat()}")
L(at, A_at, 1,
  "(i){i=i|0;return this[i<0?i+this.length:i]}")
L(from, A_from, 1,
  "(v,f,o){let a=v[$c]!=null?[...v]:$y(v);return f?a.map(f,o):a}")
L(of, A_of, 0,
  "(...a){return a}")
L(sort, A_sort, 1,
  "(f){let n=this.length;let a=[],b=[],c=0;for(let i=0;i<n;i++)if(this[i]!==undefined)a[c++]="
  "this[i];for(let d=1;d<c;d*=2){for(let e=0;e<c;e+=2*d){let i=e,j=e+d,k=e;let g=j,h=$z(j+d,c"
  ");while(k<h){let x=a[i],y=a[j];b[k++]=j>=h||(i<g&&!(f?f(x,y)>0:`${x}`>`${y}`))?(i++,x):(j+"
  "+,y)}}[a,b]=[b,a]}for(let i=0;i<n;i++)this[i]=a[i];return this}")
L(from_entries, A_fromEntries, 1,
  "(a){let o={};for(let e of a)G(o,e[0],e[1]);return o}")
L(pad_start, A_padStart, 2,
  "(n,a=' '){return $d(`${this}`,n,`${a}`)+this}")
L(pad_end, A_padEnd, 2,
  "(n,a=' '){return this+$d(`${this}`,n,`${a}`)}")
L(pad, NAME_EMPTY, 3,
  "(s,n,a){let b='';n-=s.length;while(a&&b.length<n)b+=a;return D(b,0,n>0?n:0)}")
L(compare, A_localeCompare, 1,
  "(a){return this<`${a}`?-1:+(this>`${a}`)}")
L(stringify, A_stringify, 3,
  "(v,f,a){let b=[],c=B(f);a=typeof a==='number'?D('          ',0,a):a?D(a,0,10):'';let d=(o,"
  "k,before)=>{let v=o[k];if(v!=null&&B(v.toJSON))v=v.toJSON(k);if(c)v=A(f,o,k,v);if(typeof v"
  "==='string')return $e(v);if(typeof v==='number')return v-v===0?`${v}`:'null';if(v===null||"
  "typeof v==='boolean')return`${v}`;if(typeof v!=='object')return;if(b.includes(v))C(35);b.p"
  "ush(v);let e=W(v),g=e?v:W(f)?f:R(v),h=before+a,j=[];for(let i=0;i<g.length;i++){let k=e?i:"
  "g[i],l=d(v,`${k}`,h);if(e)j.push(l||'null');else if(l)j.push($e(`${k}`)+(a?': ':':')+l)}b."
  "pop();let l=a&&j.length?h+j.join(`,${h}`)+before:j.join();return e?`[${l}]`:`{${l}}`};retu"
  "rn d({'':v},'','\\n')}")
L(collection, A_Map, 0,
  "(a){A($G,this);if(a!=null)for(let e of a)this.add?this.add(e):this.set(e[0],e[1])}")
L(clear, A_clear, 0,
  "(){let a=this.#$k,k=[];if(a)a.length=0,a.next=k;this.#$k=k;this.#$v=this.add?k:[];this.#$n"
  "=0}")
L(get, A_get, 1,
  "(k){return this.#$v[T(k,0,this.#$k)]}")
L(has, A_has, 1,
  "(k){return T(k,0,this.#$k)>=0}")
L(put, A_set, 2,
  "(a,v){let k=this.#$k;let i=T(a,0,k);if(i<0)i=k.length,k[i]=a===0?0:a,this.#$n++;this.#$v[i"
  "]=v;return this}")
L(add, A_add, 1,
  "(v){return A($F,this,v,v===0?0:v)}")
L(remove, A_delete, 1,
  "(a){let k=this.#$k,v=this.#$v,i=T(a,0,k);if(i<0)return false;delete k[i];delete v[i];if(k."
  "length>2*--this.#$n+32){this.#$k=k.next=k.flat(0);this.#$v=k===v?k.next:v.flat(0)}return t"
  "rue}")
L(size, A_size, 0,
  "(){return this.#$n}")
L(walk, NAME_EMPTY, 2,
  "(a,b){let k=a.#$k,i=0;return{__proto__:$O,next:()=>{for(;k.next;k=k.next){let c=0;while(i)"
  "if(--i in k)c++;i=c}while(i<k.length&&!(i in k))i++;if(i>=k.length)return{value:void 0,don"
  "e:!!(k=[])};let d=k[i],v=a.#$v[i++];return{value:b?b>1?[d,v]:v:d,done:false}}}}")
L(keys_of, A_keys, 0,
  "(){return U(this,0)}")
L(values_of, A_values, 0,
  "(){return U(this,1)}")
L(pairs, A_entries, 0,
  "(){return U(this,2)}")
L(each, A_forEach, 1,
  "(f,o){for(let e of U(this,2))A(f,o,e[1],e[0],this)}")
L(promise, A_Promise, 1,
  "(f){if(!B(f))C(14,f);$j(this,f)}")
L(begin, NAME_EMPTY, 3,
  "(p,f,o){let a=true;let b=state=>v=>{if(a)a=false,L(p,state,v)};try{A(f,o,b(1),b(2))}catch("
  "e){b(2)(e)}}")
L(settle, NAME_EMPTY, 3,
  "(p,a,v){if(a<2&&P(v))try{let f=v===p?C(35):v.then;if(B(f)){F(()=>$j(p,f,v));return p}}catc"
  "h(e){a=2;v=e}let b=p.#$w||[];p.#$s=a;p.#$v=v;for(let i=0;i<b.length;i++)F(b[i]);p.#$w=0;re"
  "turn p}")
L(wait, NAME_EMPTY, 0,
  "(){return{__proto__:K.prototype}}")
L(behind, NAME_EMPTY, 2,
  "(p,f){if(p.#$s)return F(f);let a=p.#$w=p.#$w||[];a[a.length]=f}")
L(await, NAME_EMPTY, 3,
  "(g,a,v){v=N(v);$k(v,()=>$N(v.#$v,g,v.#$s));return g}")
L(then, A_then, 2,
  "(a,b){if(!(this instanceof K))C(18,this);let p=M();$k(this,()=>{let c=this.#$s,v=this.#$v;"
  "let f=c<2?a:b;if(B(f))try{v=f(v);c=1}catch(e){v=e;c=2}L(p,c,v)});return p}")
L(catch, A_catch, 1,
  "(f){return this.then(void 0,f)}")
L(finally, A_finally, 1,
  "(f){return this.then(v=>N(f()).then(()=>v),e=>N(f()).then(()=>{throw e}))}")
L(resolved, A_resolve, 1,
  "(v){if(v instanceof K)return v;let p=M();L(p,1,v);return p}")
L(rejected, A_reject, 1,
  "(v){let p=M();L(p,2,v);return p}")
L(all, A_all, 1,
  "(a){return new K((ok,no)=>{let b=[];let c=1;let d=()=>{if(!--c)ok(b)};for(let p of a){let "
  "i=b.length;b[i]=void c++;N(p).then(v=>{b[i]=v;d()},no)}d()})}")
L(race, A_race, 1,
  "(a){return new K((ok,no)=>{for(let p of a)N(p).then(ok,no)})}")
L(soon, A_queueMicrotask, 1,
  "(f){F(()=>f())}")
L(date_primitive, A_toPrimitive, 1,
  "(a){return a==='number'?this.getTime():this.toString()}")
L(repeat, A_repeat, 1,
  "(n){let s=`${this}`,a='';n=+n||0;if(n<0||n*s.length>1e5)C(43);for(;;){if(n&1)a+=s;if(!(n>>"
  "=1))return a;s+=s}}")
L(listen_to, NAME_EMPTY, 5,
  "(t,b,f,o,c){let d=!!o&&(o===true||!!o.capture);t=t||S;let e=(t.#$e||[]).filter((v,i,a)=>(i"
  "-=i%4,a[i]!==b||a[i+1]!==f||a[i+2]!==d));if(c&&f)e.push(b,f,d,!!o&&o.once);t.#$e=e}")
L(listen, A_addEventListener, 2,
  "(a,f,o){X(this,a,f,o,true)}")
L(unlisten, A_removeEventListener, 2,
  "(a,f,o){X(this,a,f,o)}")
L(fire, NAME_EMPTY, 2,
  "(t,e){let a=[],b=`on${e.type}`;for(let n=t;n;n=n.parentNode||(n===$i&&S))a[a.length]=n;e.t"
  "arget=t;e.#$s=0;for(let i=-a.length;i<(e.bubbles?a.length:1)&&!e.#$s;i++){let n=a[i<0?~i:i"
  "],c=[...n.#$e||[]],d=t===S?$i.body:n;let g=n[b];if(i>=0){if(!B(g))g=d&&d.getAttribute&&(g="
  "d.getAttribute(b))?$E('event',g):0;if(g)c.push(e.type,g,false)}e.currentTarget=n;for(let j"
  "=0;j<c.length&&e.#$s<2;j+=4)if(c[j]===e.type&&c[j+2]===i<0){let f=c[j+1];if(c[j+3])X(n,e.t"
  "ype,f,c[j+2]);try{if((B(f)?A(f,n,e):f.handleEvent(e))===false&&f===g)e.preventDefault()}ca"
  "tch(x){F(()=>{throw x})}}}return!e.defaultPrevented}")
L(dispatch, A_dispatchEvent, 1,
  "(e){return $f(this||S,e)}")
L(send, NAME_EMPTY, 2,
  "(t,a){let b=a!=='load'&&a!=='error';return $f(t,new $g(a,{bubbles:b,cancelable:b}))}")
L(click, A_click, 0,
  "(){J(this,'click')}")
L(event, A_Event, 1,
  "(a,o){this.type=a;if(o)$C(this,o)}")
L(init_event, A_initEvent, 1,
  "(a,b,c,d){this.type=a;this.bubbles=b;this.cancelable=c;this.detail=d}")
L(create_event, A_createEvent, 1,
  "(){return new $g('')}")
L(prevent, A_preventDefault, 0,
  "(){if(this.cancelable)this.defaultPrevented=true}")
L(stop, A_stopPropagation, 0,
  "(){this.#$s=1}")
L(stop_all, A_stopImmediatePropagation, 0,
  "(){this.#$s=2}")
L(observer, A_IntersectionObserver, 1,
  "(f){this.#$f=f}")
L(observe, A_observe, 1,
  "(t,o){if(!o&&t.nodeType)F(()=>this.#$f([{target:t,isIntersecting:true,intersectionRatio:1}"
  "],this))}")
L(get_item, A_getItem, 1,
  "(k){return $B(this,k)?this[k]:null}")
L(set_item, A_setItem, 2,
  "(k,v){this[k]=`${v}`}")
L(remove_item, A_removeItem, 1,
  "(k){delete this[k]}")
L(clear_items, A_clear, 0,
  "(){for(let k of R(this))delete this[k]}")
L(key_at, A_key, 1,
  "(i){return R(this)[i]}")
L(items, A_length, 0,
  "(){return R(this).length}")
L(fetch, A_fetch, 1,
  "(a,o){return(async()=>{let b=O(a.url||a),p=M();o=o||{};let c=o.method||a.method,d=o.signal"
  "||a.signal;if((c&&c!=='GET'&&c!=='get')||(o.body??a.body)!=null)C(38);$l(()=>L(p,1));await"
  " p;if(d&&d.aborted)throw d.reason;let e=O(b,[0,0,0]);if(!e)e===null?C(38):await M();return"
  " $o(b,e)})()}")
L(response, NAME_EMPTY, 2,
  "(a,b){let c=b[0],d=b[1],e=k=>$n(b[2],k);return{url:a,status:d,ok:d>199&&d<300,statusText:'"
  "',redirected:false,type:'basic',bodyUsed:false,headers:{get:e,has:k=>!!e(k)},text:async()="
  ">c,json:async()=>$m(c),clone:()=>$o(a,b)}}")
L(header, NAME_EMPTY, 2,
  "(a,k){return A($P,k)==='content-type'&&a||null}")
L(named, NAME_EMPTY, 1,
  "(a){let e=new $Q(a);e.name=a;return e}")
L(aborters, A_AbortController, 0,
  "(){return class{signal={__proto__:$h.prototype,parentNode:null,aborted:false};abort(why){l"
  "et s=this.signal;if(s.aborted)return;s.aborted=true;s.reason=why||$p('AbortError');J(s,'ab"
  "ort')}}}")
L(open, A_open, 2,
  "(a,b,c){this.#$q={url:O(b),get:a==='GET'||a==='get',waits:c!==void 0&&!c,sent:false};this."
  "status=0;this.response=this.responseText=this.responseURL='';this.readyState=1;J(this,'rea"
  "dystatechange')}")
L(send_out, A_send, 1,
  "(){let q=this.#$q;if(!q||q.sent||q.waits)throw $p(q&&q.waits?'NetworkError':'InvalidStateE"
  "rror');q.sent=true;$l(()=>{if(this.#$q!==q)return;let a=q.get?O(q.url,[0,0,0]):null,b=this"
  ".responseType;if(a===void 0)return;if(a){let v=a[0];this.status=a[1];this.#$t=a[2];this.re"
  "sponseURL=q.url;if(!b||b==='text')this.responseText=v;else try{v=b==='json'?$m(v):null}cat"
  "ch(e){v=null}this.response=v}this.readyState=4;for(let e of['readystatechange',a?'load':'e"
  "rror','loadend'])if(this.#$q===q)J(this,e)})}")
L(abort, A_abort, 0,
  "(){let a=this.#$q&&this.#$q.sent&&this.readyState<4;this.#$q=this.readyState=this.status=0"
  ";if(a)for(let e of['abort','loadend'])J(this,e)}")
L(header_of, A_getResponseHeader, 1,
  "(k){return $n(this.#$t,k)}")
L(headers_of, A_getAllResponseHeaders, 0,
  "(){return this.#$t?'content-type: '+this.#$t+'\\r\\n':''}")
L(params, A_URLSearchParams, 0,
  "(v){let a=[];if(P(v))a=[...v[$c]?v:$K(v)].map(e=>[`${e[0]}`,`${e[1]}`]);else if(v!=null)fo"
  "r(let e of`${v}`.split('&')){let b=a.length||e[0]!=='?'?e:D(e,1),[k,...v]=b.split('=').map"
  "(s=>$I(s.replaceAll('+',' ')));if(b)a.push([k,v.join('=')])}this.#$p=a}")
L(params_of, A_searchParams, 0,
  "(){let p=new $H(this.search);p.#$u=this;return p}")
L(params_set, A_set, 2,
  "(k,v){let a=this.#$p,e=a.find(e=>e[0]===k);if(e)this.#$p=a.filter(x=>x===e||x[0]!==k),e[1]"
  "=`${v}`;else a.push([`${k}`,`${v}`]);Y(this)}")
L(params_append, A_append, 2,
  "(k,v){this.#$p.push([`${k}`,`${v}`]);Y(this)}")
L(params_remove, A_delete, 1,
  "(k){this.#$p=this.#$p.filter(e=>e[0]!==k);Y(this)}")
L(params_changed, NAME_EMPTY, 1,
  "(p){if(p.#$u)p.#$u.search=p}")
L(params_get, A_get, 1,
  "(k){let e=this.#$p.find(e=>e[0]===k);return e?e[1]:null}")
L(params_get_all, A_getAll, 1,
  "(k){return this.#$p.filter(e=>e[0]===k).map(e=>e[1])}")
L(params_has, A_has, 1,
  "(k){return this.#$p.some(e=>e[0]===k)}")
L(params_each, A_forEach, 1,
  "(f,o){this.#$p.forEach(e=>A(f,o,e[1],e[0],this))}")
L(params_pairs, A_entries, 0,
  "(){return this.#$p.values()}")
L(params_keys, A_keys, 0,
  "(){return this.#$p.map(e=>e[0]).values()}")
L(params_values, A_values, 0,
  "(){return this.#$p.map(e=>e[1]).values()}")
L(params_text, A_toString, 0,
  "(){return this.#$p.map(e=>e.map(s=>$J(s).replaceAll('%20','+')).join('=')).join('&')}")
L(attributes, A_attributes, 0,
  "(){let a=this.getAttributeNames().map(k=>({name:k,nodeName:k,value:this.getAttribute(k),sp"
  "ecified:true}));for(let v of[...a])a[v.name]=a[v.name]||v;a.getNamedItem=k=>a.find(v=>v.na"
  "me===k)||null;return a}")
L(form, A_form, 0,
  "(){return this.closest('form')}")
L(options, A_options, 0,
  "(){return this.querySelectorAll(this.localName==='form'?'input,select,textarea,button':'op"
  "tion')}")
L(chosen, A_selectedIndex, 0,
  "(a){let b=this.options,i=b.findIndex(o=>o.selected);if(!arguments.length)return i<0&&b.len"
  "gth?0:i;for(let i=0;i<b.length;i++)b[i].selected=i===a}")
L(import_node, A_importNode, 2,
  "(n,a){return n.cloneNode(a)}")
L(adjacent, A_insertAdjacentHTML, 2,
  "(a,v){if(typeof v!=='object')v=$A(v);a=a.toLowerCase();a==='beforebegin'?this.before(v):a="
  "=='afterbegin'?this.prepend(v):a==='beforeend'?this.append(v):this.after(v)}")
L(box, A_getBoundingClientRect, 0,
  "(){return{top:0,left:0,right:0,bottom:0,width:0,height:0,x:0,y:0}}")
L(media, A_matchMedia, 1,
  "(q){return{__proto__:$h.prototype,matches:false,media:q,addListener(){}}}")
L(title, A_title, 0,
  "(v){let t=this.querySelector('title');if(!arguments.length)return t?t.textContent:'';if(t)"
  "t.textContent=v}")
L(write_all, A_write, 1,
  "(...a){$D(a.join(''))}")
L(none, A_getEntriesByType, 1,
  "(){return[]}")
/* clang-format on */
