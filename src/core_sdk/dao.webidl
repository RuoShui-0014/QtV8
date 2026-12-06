[Global=Dao, Exposed=Dao]
interface Dao {
    readonly attribute Dao dao;
    [RaisesException] string atob(string str);
    [RaisesException] string btoa(string str);
    [CallWith=ScriptState] long long setTimeout(TimerCallback handler, optional unsigned long long timeout = 0, any... arguments);
    [CallWith=ScriptState] undefined clearTimeout(optional long long handle = 0);
    [CallWith=ScriptState] long long setInterval(TimerCallback handler, optional unsigned long long interval = 0, any... arguments);
    [CallWith=ScriptState] undefined clearInterval(optional long long handle = 0);
};
