using System;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Security.Cryptography;
using System.Globalization;
using System.Runtime.CompilerServices;
namespace SveaLocal {
 public sealed class Hero {
  static readonly ConditionalWeakTable<FrameworkElement,Hero> attached=new ConditionalWeakTable<FrameworkElement,Hero>();
  readonly FrameworkElement surface;
  readonly Border art;
  readonly double width,height;
  string file;
  ImageBrush brush;
  double z=1,x=.5,y=.5,bw,bh,oz,ox,oy;
  Point start;
  bool active;
  static double Clamp(double v,double lo,double hi){return Math.Max(lo,Math.Min(hi,v));}
  public static Hero Attach(Image shot,string path){
    var grid=(Grid)shot.Parent;
    var obj=attached.GetValue(shot,delegate(FrameworkElement el){
       var layer=new Border{IsHitTestVisible=false};
       grid.Children.Insert(1,layer);
       return new Hero(grid,layer,grid.Width,grid.Height);
    });
    obj.Load(shot.Source as BitmapSource,path);
    shot.Opacity=obj.brush==null?1:0;
    return obj;
  }
  public Hero(FrameworkElement input,Border layer,double w,double h){
    surface=input;art=layer;width=w;height=h;
    surface.MouseLeftButtonDown+=delegate(object s,MouseButtonEventArgs e){
       Point pt=e.GetPosition(surface);
       if(brush==null||pt.X<width*.35||!surface.CaptureMouse())return;
       Begin(pt);e.Handled=true;
    };
    surface.MouseMove+=delegate(object s,MouseEventArgs e){
       if(active){Drag(e.GetPosition(surface));e.Handled=true;}
    };
    surface.MouseLeftButtonUp+=delegate(object s,MouseButtonEventArgs e){
       if(!active)return;
       Drag(e.GetPosition(surface));End();surface.ReleaseMouseCapture();e.Handled=true;
    };
    surface.LostMouseCapture+=delegate{if(active)End();};
    surface.MouseWheel+=delegate(object s,MouseWheelEventArgs e){
       Point pt=e.GetPosition(surface);
       if(brush==null||active||pt.X<width*.35)return;
       Zoom(pt,e.Delta);e.Handled=true;
    };
  }
  public void Load(BitmapSource image,string path){
    active=false;brush=null;file=null;z=1;x=y=.5;
    art.Background=null;
    if(image==null||!File.Exists(path))return;
    try{
       string hash;
       using(var f=File.OpenRead(path))using(var sha=SHA256.Create())hash=BitConverter.ToString(sha.ComputeHash(f)).Replace("-","");
       file=Path.Combine(Path.GetDirectoryName(path),"LauncherPositions",hash+".txt");
       if(File.Exists(file)){
          string[] data=File.ReadAllText(file).Split(' ');
          double a,b,c;
          if(data.Length==3&&Num(data[0],out a)&&Num(data[1],out b)&&Num(data[2],out c)&&a>=1&&a<=4&&b>=0&&b<=1&&c>=0&&c<=1){z=a;x=b;y=c;}
       }
    }catch(IOException){}catch(UnauthorizedAccessException){}
    double ratio=width/height*image.PixelHeight/image.PixelWidth;
    bw=Math.Min(1,ratio);bh=Math.Min(1,1/ratio);
    brush=new ImageBrush(image){Stretch=Stretch.Fill,ViewboxUnits=BrushMappingMode.RelativeToBoundingBox};
    art.Background=brush;
    Draw();
  }
  static bool Num(string val,out double number){return double.TryParse(val,NumberStyles.Float,CultureInfo.InvariantCulture,out number);}
  void Draw(){
    double w=bw/z,h=bh/z;
    x=Clamp(x,w/2,1-w/2);y=Clamp(y,h/2,1-h/2);
    brush.Viewbox=new Rect(x-w/2,y-h/2,w,h);
  }
  public Rect Frame{get{return brush.Viewbox;}}
  public void Begin(Point p){active=true;start=p;ox=x;oy=y;oz=z;surface.Cursor=Cursors.SizeAll;}
  static double Required(double source,double dest,double span){
    return span*Math.Max(dest/source,(1-dest)/(1-source));
  }
  public void Drag(Point p){
    double dx=(p.X-start.X)/width,dy=(p.Y-start.Y)/height;
    if(Math.Abs(p.X-start.X)<4&&Math.Abs(p.Y-start.Y)>=4)dx=0;
    if(Math.Abs(p.Y-start.Y)<4&&Math.Abs(p.X-start.X)>=4)dy=0;
    double ax=Clamp(start.X/width,.25,.75),ay=Clamp(start.Y/height,.25,.75);
    double sx=ox+(ax-.5)*bw/oz,sy=oy+(ay-.5)*bh/oz;
    z=Clamp(Math.Max(Required(sx,ax+dx,bw),Required(sy,ay+dy,bh)),oz,4);
    x=sx+(.5-ax-dx)*bw/z;y=sy+(.5-ay-dy)*bh/z;Draw();
  }
  public void End(){active=false;surface.ClearValue(FrameworkElement.CursorProperty);Save();}
  public void Zoom(Point p,int delta){
    double old=z;
    z=Clamp(z*Math.Pow(1.12,delta/120.0),1,4);
    x+=(p.X/width-.5)*bw*(1/old-1/z);y+=(p.Y/height-.5)*bh*(1/old-1/z);
    Draw();Save();
  }
  void Save(){
    if(file==null)return;
    string tmp=file+"."+Guid.NewGuid().ToString("N");
    try{
       Directory.CreateDirectory(Path.GetDirectoryName(file));
       try{
         File.WriteAllText(tmp,string.Format(CultureInfo.InvariantCulture,"{0:R} {1:R} {2:R}",z,x,y));
         if(File.Exists(file))File.Replace(tmp,file,null);else File.Move(tmp,file);
       }finally{if(File.Exists(tmp))File.Delete(tmp);}
    }catch(IOException e){surface.ToolTip=e.Message;}catch(UnauthorizedAccessException e){surface.ToolTip=e.Message;}
  }
 }
}
