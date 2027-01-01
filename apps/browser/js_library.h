/* L(what it is called in C, its name, `length`, its text from the bracket on). Made from
 * js_library.js by tests/js/tables.py. */
/* clang-format off */
L(primitive, A_d_primitive, 2,
  "(v,a){let f=v[$toPrimitive];if(f!=null){let r=$call(f,v,a);if(!$object(r))return r}else fo"
  "r(let i=0;i<2;i++){let f=(a==='string')===!i?v.toString:v.valueOf;if(typeof f==='function'"
  "){let r=$call(f,v);if(!$object(r))return r}}$throw(31)}")
L(fields, A_d_fields, 2,
  "(o,a){for(let i=0;i<a.length;i+=2){let f=a[i+1];$define(o,a[i],f&&$call(f,o))}}")
L(base, NAME_EMPTY, 0,
  "(){}")
L(derived, NAME_EMPTY, 0,
  "(...a){super(...a)}")
L(gather, A_d_gather, 2,
  "(i,a){let b=[];for(let r;!(r=$call(a,i)).done;)b[b.length]=r.value;return b}")
L(result, NAME_EMPTY, 1,
  "(r){return{done:r.done,value:r.value}}")
L(join, NAME_EMPTY, 2,
  "(a,b){let c='';if($join(a))try{for(let i=0;i<a.length;i++){let v=a[i];if(i)c+=b;if(v!=null"
  ")c+=`${v}`}}finally{$join()}return c}")
L(copy, A_d_copy, 2,
  "(o,v){let k=$keys(v);for(let i=0;i<k.length;i++)$define(o,k[i],v[k[i]]);return o}")
L(others, A_d_others, 2,
  "(v,a){let k=$keys(v),o={};next:for(let i=0;i<k.length;i++){for(let j=0;j<a.length;j++)if(a"
  "[j]===k[i])continue next;$define(o,k[i],v[k[i]])}return o}")
L(instance, A_d_instance, 2,
  "(v,f){return!!f[$hasInstance](v)}")
L(list, A_d_array, 1,
  "(v){let a=[],n=v.length;for(let i=0;i<n;i++)a[i]=v[i];return a}")
L(bind, A_bind, 1,
  "(o,...a){let f=this;if(typeof f!=='function')$throw(14,f);return function(...b){if(new.tar"
  "get)return new f(...a,...b);return $call($apply,f,o,a.length?[...a,...b]:b)}}")
L(create, A_create, 2,
  "(a,b){let o=$make(a);return b===undefined?o:$defineAll(o,b)}")
L(define_all, A_defineProperties, 2,
  "(o,a){let k=$keys(a);for(let i=0;i<k.length;i++)$defineProperty(o,k[i],a[k[i]]);return o}")
L(values, A_values, 1,
  "(o){let k=$keys(o),a=[];for(let i=0;i<k.length;i++)a[i]=o[k[i]];return a}")
L(entries, A_entries, 1,
  "(o){let k=$keys(o),a=[];for(let i=0;i<k.length;i++)a[i]=[k[i],o[k[i]]];return a}")
L(assign, A_assign, 2,
  "(o,...a){for(let i=0;i<a.length;i++){let v=a[i];if(v==null)continue;let k=$keys(v);for(let"
  " j=0;j<k.length;j++)o[k[j]]=v[k[j]]}return o}")
L(for_each, A_forEach, 1,
  "(f,o){for(let i=0;i<this.length;i++)if(i in this)$call(f,o,this[i],i,this)}")
L(map, A_map, 1,
  "(f,o){let a=[],n=this.length;for(let i=0;i<n;i++)if(i in this)a[i]=$call(f,o,this[i],i,thi"
  "s);a.length=n;return a}")
L(filter, A_filter, 1,
  "(f,o){let a=[];for(let i=0;i<this.length;i++)if(i in this){let v=this[i];if($call(f,o,v,i,"
  "this))a[a.length]=v}return a}")
L(reduce, A_reduce, 1,
  "(f,v){let i=0;if(arguments.length<2){while(i<this.length&&!(i in this))i++;if(i>=this.leng"
  "th)$throw(32);v=this[i++]}for(;i<this.length;i++)if(i in this)v=$call(f,undefined,v,this[i"
  "],i,this);return v}")
L(swap, A_d_replace, 4,
  "(a,b,c,d){let s=`${a}`,e=$global(b),f=typeof c==='function';if(e==null)b=`${b}`;else d=e;i"
  "f(!f)c=`${c}`;let g='',h=0,j=0;for(let m;m=$exec(b,s,j);){let i=m.index;j=i+m[0].length;g+"
  "=$slice(s,h,i)+(f?`${c(...m,i,s)}`:$fill(c,m));h=j;if(h===i)j++;if(!d)break}return g+$slic"
  "e(s,h)}")
L(replace, A_replace, 2,
  "(a,b){return $replace(this,a,b)}")
L(replace_all, A_replaceAll, 2,
  "(a,b){return $replace(this,a,b,true)}")
L(find_all, A_d_findAll, 3,
  "(a,s,b){let c=[];for(let m,d=0;m=$exec(a,s,d);){c[c.length]=b?m[0]:m;d=m.index+(m[0].lengt"
  "h||1)}return c}")
L(match, A_match, 1,
  "(a){let s=`${this}`;if($global(a)==null)a=new $RegExp(a);if(!$global(a))return $exec(a,s,0"
  ");let b=$findAll(a,s,true);return b.length?b:null}")
L(match_all, A_matchAll, 1,
  "(a){if($global(a)==null)a=new $RegExp(a,'g');return $call($values,$findAll(a,`${this}`))}")
L(search, A_search, 1,
  "(a){let m=$exec($global(a)==null?new $RegExp(a):a,`${this}`,0);return m?m.index:-1}")
L(split, A_split, 2,
  "(a,b){let s=`${this}`,c=[];let d=0,e=0;for(let m;m=$exec(a,s,e);){let i=m.index,f=i+m[0].l"
  "ength;if(i>=s.length&&d<i)break;if(f===d){if(!s)return c;e=i+1;continue}m[0]=$slice(s,d,i)"
  ";for(let i=0;i<m.length;i++)c[c.length]=m[i];d=e=f}c[c.length]=$slice(s,d);if(b<c.length)c"
  ".length=b;return c}")
L(regex_text, A_toString, 0,
  "(){return`/${this.source}/${this.flags}`}")
L(seek, A_d_seek, 4,
  "(a,f,o,b){for(let i=0;i<a.length;i++)if(!$call(f,o,a[i],i,a)===!!b)return i;return-1}")
L(find, A_find, 1,
  "(f,o){return this[$seek(this,f,o)]}")
L(find_index, A_findIndex, 1,
  "(f,o){return $seek(this,f,o)}")
L(some, A_some, 1,
  "(f,o){return $seek(this,f,o)>=0}")
L(every, A_every, 1,
  "(f,o){return $seek(this,f,o,true)<0}")
L(last_index_of, A_lastIndexOf, 1,
  "(v){let i=this.length;while(i--&&this[i]!==v);return i}")
L(fill, A_fill, 1,
  "(v,a=0,b=this.length){for(;a<b;a++)this[a]=v;return this}")
L(flat, A_flat, 0,
  "(a=1){let b=[];for(let i=0;i<this.length;i++)if(i in this){let v=this[i];b=b.concat(a>0&&$"
  "isArray(v)?v.flat(a-1):[v])}return b}")
L(flat_map, A_flatMap, 1,
  "(f,o){return this.map(f,o).flat()}")
L(at, A_at, 1,
  "(i){i=i|0;return this[i<0?i+this.length:i]}")
L(from, A_from, 1,
  "(v,f,o){let a=v[$iterator]!=null?[...v]:$list(v);return f?a.map(f,o):a}")
L(of, A_of, 0,
  "(...a){return a}")
L(sort, A_sort, 1,
  "(f){let n=this.length;let a=[],b=[],c=0;for(let i=0;i<n;i++)if(this[i]!==undefined)a[c++]="
  "this[i];for(let d=1;d<c;d*=2){for(let e=0;e<c;e+=2*d){let i=e,j=e+d,k=e;let g=j,h=$min(j+d"
  ",c);while(k<h){let x=a[i],y=a[j];b[k++]=j>=h||(i<g&&!(f?f(x,y)>0:`${x}`>`${y}`))?(i++,x):("
  "j++,y)}}[a,b]=[b,a]}for(let i=0;i<n;i++)this[i]=a[i];return this}")
L(from_entries, A_fromEntries, 1,
  "(a){let o={};for(let e of a)$define(o,e[0],e[1]);return o}")
L(pad_start, A_padStart, 2,
  "(n,a=' '){return $pad(`${this}`,n,`${a}`)+this}")
L(pad_end, A_padEnd, 2,
  "(n,a=' '){return this+$pad(`${this}`,n,`${a}`)}")
L(pad, A_d_pad, 3,
  "(s,n,a){let b='';n-=s.length;while(a&&b.length<n)b+=a;return $slice(b,0,n>0?n:0)}")
L(compare, A_localeCompare, 1,
  "(a){return this<`${a}`?-1:+(this>`${a}`)}")
L(stringify, A_stringify, 3,
  "(v,f,a){let b=[],c=typeof f==='function';a=typeof a==='number'?$slice('          ',0,a):a?"
  "$slice(a,0,10):'';let d=(o,k,before)=>{let v=o[k];if(v!=null&&typeof v.toJSON==='function'"
  ")v=v.toJSON(k);if(c)v=$call(f,o,k,v);if(typeof v==='string')return $quote(v);if(typeof v=="
  "='number')return v-v===0?`${v}`:'null';if(v===null||typeof v==='boolean')return`${v}`;if(t"
  "ypeof v!=='object')return;if(b.includes(v))$throw(35);b.push(v);let e=$isArray(v),g=e?v:$i"
  "sArray(f)?f:$ownKeys(v),h=before+a,j=[];for(let i=0;i<g.length;i++){let k=e?i:g[i],l=d(v,`"
  "${k}`,h);if(e)j.push(l||'null');else if(l)j.push($quote(`${k}`)+(a?': ':':')+l)}b.pop();le"
  "t l=a&&j.length?h+j.join(`,${h}`)+before:j.join();return e?`[${l}]`:`{${l}}`};return d({''"
  ":v},'','\\n')}")
L(collection, A_Map, 0,
  "(a){$call($clear,this);if(a!=null)for(let e of a)this.add?this.add(e):this.set(e[0],e[1])}")
L(clear, A_clear, 0,
  "(){let a=this.#$k,k=[];if(a)a.length=0,a.next=k;this.#$k=k;this.#$v=this.add?k:[];this.#$n"
  "=0}")
L(get, A_get, 1,
  "(k){return this.#$v[$find(k,0,this.#$k)]}")
L(has, A_has, 1,
  "(k){return $find(k,0,this.#$k)>=0}")
L(put, A_set, 2,
  "(a,v){let k=this.#$k;let i=$find(a,0,k);if(i<0)i=k.length,k[i]=a===0?0:a,this.#$n++;this.#"
  "$v[i]=v;return this}")
L(add, A_add, 1,
  "(v){return $call($put,this,v,v===0?0:v)}")
L(remove, A_delete, 1,
  "(a){let k=this.#$k,v=this.#$v,i=$find(a,0,k);if(i<0)return false;delete k[i];delete v[i];i"
  "f(k.length>2*--this.#$n+32){this.#$k=k.next=k.flat(0);this.#$v=k===v?k.next:v.flat(0)}retu"
  "rn true}")
L(size, A_size, 0,
  "(){return this.#$n}")
L(walk, A_d_walk, 2,
  "(a,b){let k=a.#$k,i=0;return{__proto__:$Iterator,next:()=>{for(;k.next;k=k.next){let c=0;w"
  "hile(i)if(--i in k)c++;i=c}while(i<k.length&&!(i in k))i++;if(i>=k.length)return{value:voi"
  "d 0,done:!!(k=[])};let d=k[i],v=a.#$v[i++];return{value:b?b>1?[d,v]:v:d,done:false}}}}")
L(keys_of, A_keys, 0,
  "(){return $walk(this,0)}")
L(values_of, A_values, 0,
  "(){return $walk(this,1)}")
L(pairs, A_entries, 0,
  "(){return $walk(this,2)}")
L(each, A_forEach, 1,
  "(f,o){for(let e of $walk(this,2))$call(f,o,e[1],e[0],this)}")
L(promise, A_Promise, 1,
  "(f){if(typeof f!=='function')$throw(14,f);this.#$w=[];$begin(this,f)}")
L(begin, A_d_begin, 3,
  "(p,f,o){let a=true;let b=state=>v=>{if(a)a=false,$settle(p,state,v)};try{$call(f,o,b(1),b("
  "2))}catch(e){b(2)(e)}}")
L(settle, A_d_settle, 3,
  "(p,a,v){if(a<2&&v!==null&&(typeof v==='object'||typeof v==='function'))try{let f=v===p?$th"
  "row(35):v.then;if(typeof f==='function')return $later(()=>$begin(p,f,v))}catch(e){a=2;v=e}"
  "let b=p.#$w;p.#$s=a;p.#$v=v;for(let i=0;i<b.length;i++)$later(b[i]);p.#$w=[]}")
L(wait, A_d_wait, 0,
  "(){let p={__proto__:$Promise.prototype};p.#$w=[];return p}")
L(then, A_then, 2,
  "(a,b){let p=$wait(),c=this.#$w,d=()=>{let g=this.#$s,v=this.#$v;let f=g<2?a:b;if(typeof f="
  "=='function')try{v=f(v);g=1}catch(e){v=e;g=2}$settle(p,g,v)};if(this.#$s)$later(d);else c["
  "c.length]=d;return p}")
L(catch, A_catch, 1,
  "(f){return this.then(void 0,f)}")
L(finally, A_finally, 1,
  "(f){return this.then(v=>$resolve(f()).then(()=>v),e=>$resolve(f()).then(()=>{throw e}))}")
L(resolved, A_resolve, 1,
  "(v){if(v instanceof $Promise)return v;let p=$wait();$settle(p,1,v);return p}")
L(rejected, A_reject, 1,
  "(v){let p=$wait();$settle(p,2,v);return p}")
L(all, A_all, 1,
  "(a){return new $Promise((ok,no)=>{let b=[];let c=1;let d=()=>{if(!--c)ok(b)};for(let p of "
  "a){let i=b.length;b[i]=void c++;$resolve(p).then(v=>{b[i]=v;d()},no)}d()})}")
L(race, A_race, 1,
  "(a){return new $Promise((ok,no)=>{for(let p of a)$resolve(p).then(ok,no)})}")
L(soon, A_queueMicrotask, 1,
  "(f){$later(()=>f())}")
L(date_primitive, A_toPrimitive, 1,
  "(a){return a==='number'?this.getTime():this.toString()}")
L(repeat, A_repeat, 1,
  "(n){let s=`${this}`,a='';n=+n||0;if(n<0||n*s.length>1e5)$throw(42);for(;;){if(n&1)a+=s;if("
  "!(n>>=1))return a;s+=s}}")
/* clang-format on */
