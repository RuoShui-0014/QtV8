## js和c++桥接代码自动生成工具

### 类型映射 (idl <-> c++) 
    + boolean           - bool
    + string            - std::string
    + int16             - int16_t
    + uint16            - uint16_t
    + int32             - int32_t
    + uint32            - uint32_t
    + int64             - int64_t
    + uint64            - uint64_t
    + double            - double
    + null              - nullptr

### 结构说明

```json
{
  "namespace": "dweb",      // 生成模板所在的命名空间

  "interface": {
    "name": "Window",       // 接口名
    "parent": "WindowProperties",   // 父类名
    "tag": 14,              // tag 标志
    "maxSubclassTag": 15,   // maxTag标志
    "flags": [
        "NoInterfaceObject",// 表示该接口不暴露接口到全局对象上，也没有构造函数。如果使用该标志下面的 "constructor" 字段就不用实现
    ]
  },

  "constructor": {
    "args": [ "string", "?uint32" ], // 构造函数参数的类型, “?” 表示可选参数，前面的都为必选参数，参数长度为必选参数个数
    "flags": [
        "Illegal", // 表示构造函数不可构造新实例，抛出异常。若没有这个标志则有构造函数，需要在c++接口类中实现 static Window* Create(); 函数
    ]
  },

  "handler": [
    { "name": "getter", "args": [ "uint32" ] }
  ],

  "attributes": [   // getter/setter 属性访问设置器
    // 表示属性名为 window1，为只读，属性类型为 Window，标志 kInstance 表示属性实现在实例对象上
    { "name": "window1", "writable": false, "return": "Window", "flags": ["kInstance"] }
    // 表示属性名为 window2，可读可写，属性类型为 Window，标志 kPrototype 表示属性实现在原型对象上
    { "name": "window2", "writable": true, "return": "Window", "flags": ["kPrototype"] }
  ],

  "operations": [   // 成员方法
    // 表示函数名为 atob，参数为 string 类型，返回值类型为 string，标志 kInstance 表示属性实现在实例对象上，ScriptState表示c++层面的atob函数第一个参数需要 ScriptState 类型，ScriptState表示js运行状态，不用自己实现，使用即可，所有flags字段中都可使用
    { "name": "atob", "args": [ "string" ], "return": "string", "flags": ["kInstance", "ScriptState" ] },
    // 表示函数名为 btoa，参数为 string 类型，返回值类型为 string，标志 kPrototype 表示属性实现在原型对象上
    { "name": "btoa", "args": [ "string" ], "return": "string", "flags": ["kPrototype"] }
  ],

  "exposed_constructs": [ // 在该接口上需要暴露的接口。一般只有全局对象才会实现
    // 接口名 Window，类型为 Window，实现在实例对象
    { "name": "Window", "type": "Window", "flags": ["kInstance"] },
    // 接口名 EventTarget，类型为 EventTarget，实现在实例对象
    { "name": "EventTarget", "type": "EventTarget", "flags": ["kInstance"] }
  ]
  
}
```