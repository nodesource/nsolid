export type PackageType = 'commonjs' | 'module' | 'none'
export type PackageConfig = {
  name?: string
  main?: any
  type: PackageType
  exports?: string | string[] | Record<string, unknown>
  imports?: string | string[] | Record<string, unknown>
  private?: boolean
}
export type DeserializedPackageConfig = {
  data: PackageConfig,
  exists: boolean,
  path: string,
}
export type SerializedPackageConfig = [
  PackageConfig['name'],
  PackageConfig['main'],
  PackageConfig['type'],
  string | undefined, // exports
  string | undefined, // imports
  DeserializedPackageConfig['path'], // pjson file path
  string | undefined, // nsolid
  string | undefined, // dependencies
  string | undefined, // optionalDependencies
  string | undefined, // bundledDependencies
  string | undefined, // version
  PackageConfig['private'], // private
]

export interface ModulesBinding {
  readPackageJSON(path: string): SerializedPackageConfig | undefined;
  getNearestParentPackageJSONType(path: string): PackageConfig['type']
  getNearestParentPackageJSON(path: string): SerializedPackageConfig | undefined
  getRootPackageJSON(path: string): SerializedPackageConfig | undefined
  getPackageScopeConfig(path: string): SerializedPackageConfig | undefined
  getPackageType(path: string): PackageConfig['type'] | undefined
  enableCompileCache(path?: string): { status: number, message?: string, directory?: string }
  getCompileCacheDir(): string | undefined
  flushCompileCache(keepDeserializedCache?: boolean): void
}
