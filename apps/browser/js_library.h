/* L(what it is called in C, its name, `length`, its text from the bracket on). Made from
 * js_library.js by tests/js/tables.py. */
/* clang-format off */
L(primitive, A_d_primitive, 2,
  "(v,a){let f=v[$toPrimitive];if(f!=null){let r=$call(f,v,a);if(!$object(r))return r}else fo"
  "r(let i=0;i<2;i++){let f=(a==='string')===!i?v.toString:v.valueOf;if(typeof f==='function'"
  "){let r=$call(f,v);if(!$object(r))return r}}$throw(27)}")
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
  "(o,...a){let f=this;if(typeof f!=='function')$throw(10,f);return function(...b){if(new.tar"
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
  "th)$throw(28);v=this[i++]}for(;i<this.length;i++)if(i in this)v=$call(f,undefined,v,this[i"
  "],i,this);return v}")
/* clang-format on */
