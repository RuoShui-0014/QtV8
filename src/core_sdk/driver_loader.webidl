[Exposed=Dao]
interface DriverLoader {
    constructor();
    string print();
    undefined load(string url, string name);
    undefined unload();
};
