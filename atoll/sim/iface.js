// org.atoll.Sim, the simulator's remote control (control.js serves it, call.js calls it)
export const IFACE = `<node><interface name="org.atoll.Sim">
  <method name="State"><arg type="s" direction="out"/></method>
  <method name="Screenshot"><arg type="s" name="path" direction="in"/><arg type="s" direction="out"/></method>
  <method name="Tap"><arg type="d" name="x" direction="in"/><arg type="d" name="y" direction="in"/></method>
  <method name="LongPress"><arg type="d" name="x" direction="in"/><arg type="d" name="y" direction="in"/>
    <arg type="u" name="ms" direction="in"/></method>
  <method name="Swipe"><arg type="d" name="x0" direction="in"/><arg type="d" name="y0" direction="in"/>
    <arg type="d" name="x1" direction="in"/><arg type="d" name="y1" direction="in"/>
    <arg type="u" name="ms" direction="in"/></method>
  <method name="Click"><arg type="d" name="x" direction="in"/><arg type="d" name="y" direction="in"/>
    <arg type="u" name="button" direction="in"/></method>
  <method name="Scroll"><arg type="d" name="x" direction="in"/><arg type="d" name="y" direction="in"/>
    <arg type="d" name="dx" direction="in"/><arg type="d" name="dy" direction="in"/></method>
  <method name="Type"><arg type="s" name="text" direction="in"/></method>
  <method name="Key"><arg type="s" name="combo" direction="in"/></method>
  <method name="Launch"><arg type="s" name="app" direction="in"/><arg type="s" direction="out"/></method>
  <method name="Find"><arg type="s" name="text" direction="in"/><arg type="s" direction="out"/></method>
  <method name="Unlock"/>
  <method name="Lock"/>
  <method name="Eval"><arg type="s" name="code" direction="in"/><arg type="s" direction="out"/></method>
</interface></node>`;
