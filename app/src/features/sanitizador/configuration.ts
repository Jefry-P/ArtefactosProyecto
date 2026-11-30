const bytes=(s:string)=>new TextEncoder().encode(s).length;
function ipv4(s:string):number{
 const parts=s.split('.');
 if(parts.length!==4||parts.some(p=>! /^(0|[1-9]\d{0,2})$/.test(p)||Number(p)>255))throw new Error('Introduce una IPv4 y una máscara válidas.');
 return parts.reduce((n,p)=>(n*256+Number(p))>>>0,0);
}
export function validateAp(a:{ssid:string;wifi_password:string;ipv4:string;netmask:string}){
 if(!a.ssid||bytes(a.ssid)>32||a.ssid.includes('\0'))throw new Error('El SSID debe ocupar entre 1 y 32 bytes UTF-8.');
 if(bytes(a.wifi_password)<8||bytes(a.wifi_password)>63||a.wifi_password.includes('\0'))throw new Error('La contraseña debe ocupar entre 8 y 63 bytes UTF-8.');
 const ip=ipv4(a.ipv4),mask=ipv4(a.netmask),inverse=(~mask)>>>0;
 const prefix=32-Math.log2(inverse+1);
 if(!Number.isInteger(prefix)||prefix<16||prefix>30)throw new Error('Usa una máscara continua entre /16 y /30.');
 const privateIp=(ip>>>24)===10||(ip>>>20)===0xac1||(ip>>>16)===0xc0a8;
 if(!privateIp)throw new Error('Usa una IPv4 privada: 10.x.x.x, 172.16–31.x.x o 192.168.x.x.');
 if(!ip||(ip&inverse)===0||(ip&inverse)===inverse)throw new Error('Usa una dirección de host, distinta de red y broadcast.');
}
export function validateDoh(a:{endpoint:string;ca_certificate:string}){
 let u:URL;try{u=new URL(a.endpoint);}catch{throw new Error('Introduce una URL HTTPS válida.');}
 if(u.protocol!=='https:'||!u.hostname||u.username||u.password||u.search||u.hash||a.endpoint.length>256)throw new Error('Usa HTTPS sin credenciales, consulta ni fragmento (máximo 256 caracteres).');
 if(a.ca_certificate.length>1536||a.ca_certificate.includes('\0')||a.ca_certificate.includes('PRIVATE KEY')||!/^-----BEGIN CERTIFICATE-----[\s\S]+-----END CERTIFICATE-----$/.test(a.ca_certificate))throw new Error('Introduce un certificado CA público PEM de hasta 1536 caracteres, sin clave privada.');
}
